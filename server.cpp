#include <iostream>
#include <atomic>
#include <stdexcept>
#include <chrono>
#include <mutex>
#include <algorithm>
#include <sstream>
#include <iomanip>
#include <ctime>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include "http.h"
#include "socket.h"
#include "thread_pool.h"
#include "options.h"
#include "event_loop.h"

static constexpr int TIMEOUT = 5000;                      // Timeout in milliseconds
static constexpr int MAX_PENDING_CONNECTIONS = 128;       // Number of pending connections that can be queued
static constexpr int MAX_REQUESTS_PER_CONNECTION = 100;   // Maximum number of requests handleRequest can loop
static std::atomic<bool> stopRequested{false};            // Set to true to stop the server loop
static constexpr std::size_t WORKER_THREADS = 32;         // connections served at the same time
static constexpr std::size_t MAX_QUEUED_CONNECTIONS = 64; // accepted, waiting for a free worker

void sendServerError(Socket &client)
{
    try
    {
        client.sendAll(makeErrorResponse(500, "Internal Server Error").toString());
    }
    catch (...)
    {
        std::cerr << "Failed to send error response to client." << std::endl;
    }
}

void onStopSignal(int)
{
    stopRequested = true;
}

void logRequest(const std::string &rawRequest, const HttpResponse &response,
                std::chrono::steady_clock::duration elapsed)
{
    std::string sanitized;
    sanitized.reserve(std::min<std::size_t>(rawRequest.size(), 200));
    const std::size_t lineEnd = std::min(rawRequest.find("\r\n"), rawRequest.size());
    for (std::size_t i = 0; i < lineEnd && sanitized.size() < 200; ++i)
    {
        unsigned char c = static_cast<unsigned char>(rawRequest[i]);
        if (c == '"' || c == '\\')
            sanitized += '\\'; // write " as \" so it can't end the quoted field early (and \ as \\, so \" stays unambiguous)
        sanitized += (c >= 32 && c <= 126) ? static_cast<char>(c) : '?';
    }

    const std::size_t bytes = response.omitBody ? 0 : response.contentLength();
    const double milliseconds =
        std::chrono::duration<double, std::milli>(elapsed).count();

    const std::string time = formatLogTime(std::time(nullptr));

    std::ostringstream line;
    line << time << " \"" << sanitized << "\" " << response.status << ' '
         << bytes << ' ' << std::fixed << std::setprecision(1)
         << milliseconds << "ms";

    static std::mutex logMutex;
    std::lock_guard<std::mutex> lock(logMutex);
    std::cout << line.str() << std::endl;
}

void handleClient(Socket client, const std::string &root)
{
    try
    {
        // Drop clients that go silent
        if (!client.setReceiveTimeout(TIMEOUT))
        {
            std::cerr << "Failed to set receive timeout: " << lastSocketError() << std::endl;
            return;
        }
        // Drop clients that stop reading
        if (!client.setSendTimeout(TIMEOUT))
        {
            std::cerr << "Failed to set send timeout: " << lastSocketError() << std::endl;
            return;
        }
        for (int loop = 0; loop < MAX_REQUESTS_PER_CONNECTION; loop++)
        {
            auto requestOpt = client.readRequest();
            if (!requestOpt)
            {
                return; // Failed to read request or request was too large
            }
            const auto start = std::chrono::steady_clock::now();
            HttpResponse response = handleRequest(*requestOpt, root);
            if (loop == MAX_REQUESTS_PER_CONNECTION - 1 || stopRequested)
            {
                response.headers["Connection"] = "close";
            }
            // Send the response headers and body to the client, logging the request afterward
            if (!client.sendAll(response.headerText()) ||
                !response.writeBody([&client](const std::string &piece)
                                    { return client.sendAll(piece); }))
            {
                std::cerr << "Failed to send response." << std::endl;
                return;
            }
            logRequest(*requestOpt, response, std::chrono::steady_clock::now() - start);
            if (!responseKeepsAlive(response))
            {
                return;
            }
        }
    }
    catch (const std::exception &e)
    {
        std::cerr << "Exception in client handler: " << e.what() << std::endl;
        sendServerError(client);
    }
    catch (...)
    {
        std::cerr << "Unknown exception in client handler." << std::endl;
        sendServerError(client);
    }
}

int main(int argc, char *argv[])
{
    const std::optional<ServerOptions> options = parseArguments(argc, argv);
    if (!options)
    {
        std::cerr << usageText();
        return 2;
    }
    else if (options->showHelp)
    {
        std::cout << usageText();
        return 0;
    }
    else if (!std::filesystem::is_directory(options->root))
    {
        std::cerr << "Error: The specified root directory '" << options->root << "' does not exist or is not a directory." << std::endl;
        return 1;
    }
    WinsockSession session;
    if (!session.isInitialized())
    {
        std::cerr << "Failed to initialize Winsock: " << lastSocketError() << std::endl;
        return 1;
    }
    Socket serverSocket;
    if (!serverSocket.isValid())
    {
        std::cerr << "Failed to create socket: " << lastSocketError() << std::endl;
        return 1;
    }
    if (!serverSocket.bind(options->port))
    {
        std::cerr << "Failed to bind socket: " << lastSocketError() << std::endl;
        return 1;
    }
    if (!serverSocket.listen(MAX_PENDING_CONNECTIONS))
    {
        std::cerr << "Failed to listen: " << lastSocketError() << std::endl;
        return 1;
    }
    const std::string root = options->root;
    std::cout << "Server is listening on port " << options->port << "..." << std::endl;
    std::signal(SIGINT, onStopSignal);
    std::signal(SIGTERM, onStopSignal);
#ifdef __linux__
    const LoopResult result = runEventLoop(serverSocket, root, logRequest, stopRequested);
    if (result == LoopResult::CouldNotStart)
    {
        std::cerr << "Failed to start the event loop: " << lastSocketError() << std::endl;
        return 1;
    }
    if (result == LoopResult::StoppedCleanly)
    {
        std::cout << "Stopped cleanly." << std::endl;
    }
    else
    {
        std::cout << "Stopped with connections still open after 10 seconds." << std::endl;
    }
    return 0;
#else
    ThreadPool<Socket> pool(WORKER_THREADS, MAX_QUEUED_CONNECTIONS,
                            [root](Socket client)
                            { handleClient(std::move(client), root); });

    // Main server loop: accept connections and handle requests
    while (!stopRequested)
    {
        if (!serverSocket.waitReadable(500))
        {
            continue;
        }
        Socket clientSocket = serverSocket.accept();
        if (!clientSocket.isValid())
        {
            std::cerr << "Failed to accept client connection: " << lastSocketError() << std::endl;
            continue;
        }
        if (!pool.submit(std::move(clientSocket)))
        {
            std::cerr << "Server busy, connection refused." << std::endl;
        }
    }
    std::cout << "Shutting down..." << std::endl;
    serverSocket.close();
    const bool finished = pool.shutdown(std::chrono::steady_clock::now() + std::chrono::seconds(10));
    if (finished)
    {
        std::cout << "Stopped cleanly." << std::endl;
        return 0; // the pool's destructor joins the (now idle) workers
    }
    std::cout << "Stopped with connections still open after 10 seconds." << std::endl;
    std::_Exit(0); // skip destructors: a stuck worker can't be joined.
#endif
}
