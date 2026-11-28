#include <iostream>
#include <thread>
#include <atomic>
#include <stdexcept>
#include <chrono>
#include <mutex>
#include <algorithm>
#include <sstream>
#include <iomanip>
#include <ctime>
#include <csignal>
#include "http.h"
#include "socket.h"

static constexpr int PORT = 8080;
static constexpr int TIMEOUT = 5000;                    // Timeout in milliseconds
static constexpr int MAX_PENDING_CONNECTIONS = 5;       // Number of pending connections that can be queued
static constexpr int MAX_CLIENTS = 100;                 // Maximum number of concurrent clients
static constexpr int MAX_REQUESTS_PER_CONNECTION = 100; // Maximum number of requests handleRequest can loop
static std::atomic<int> activeClients{0};               // Atomic counter to track the number of active clients
static std::atomic<bool> stopRequested{false};          // Set to true to stop the server loop
static constexpr const char *DOCUMENT_ROOT = "public";  // Root directory for serving static files

struct ClientCounter
{
    ~ClientCounter() { activeClients--; } // Decrement the active client count when a client is destroyed
};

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

    const std::size_t bytes = response.omitBody ? 0 : response.body.size();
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

void handleClient(Socket client)
{
    ClientCounter clientCounter;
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
            HttpResponse response = handleRequest(*requestOpt, DOCUMENT_ROOT);
            if (loop == MAX_REQUESTS_PER_CONNECTION - 1 || stopRequested)
            {
                response.headers["Connection"] = "close";
            }
            if (!client.sendAll(response.toString()))
            {
                std::cerr << "Failed to send response: " << lastSocketError() << std::endl;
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

int main()
{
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
    if (!serverSocket.bind(PORT))
    {
        std::cerr << "Failed to bind socket: " << lastSocketError() << std::endl;
        return 1;
    }
    if (!serverSocket.listen(MAX_PENDING_CONNECTIONS))
    {
        std::cerr << "Failed to listen: " << lastSocketError() << std::endl;
        return 1;
    }
    std::cout << "Server is listening on port " << PORT << "..." << std::endl;
    std::signal(SIGINT, onStopSignal);
    std::signal(SIGTERM, onStopSignal);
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
        if (activeClients.load() >= MAX_CLIENTS)
        {
            std::cerr << "Maximum number of clients reached." << std::endl;
            continue;
        }
        try
        {
            activeClients++;                                             // Increment the active client count before starting the thread
            std::thread(handleClient, std::move(clientSocket)).detach(); // Handle each client in a separate thread
        }
        catch (const std::system_error &e)
        {
            std::cerr << "Failed to create thread for client: " << e.what() << std::endl;
            activeClients--;
        }
    }
    std::cout << "Shutting down..." << std::endl;
    serverSocket.close();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (activeClients > 0 && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    if (activeClients > 0)
    {
        std::cout << "Stopped with " << activeClients.load() << " client(s) still connected" << std::endl;
    }
    else
    {
        std::cout << "Stopped cleanly." << std::endl;
    }
    return 0;
}