#include <iostream>

#ifdef __linux__
#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <sys/resource.h>
#include <thread>
#include <utility>
#include <vector>

#include "event_loop.h"

// These tests run the real event loop in a second thread and visit it through real sockets

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

const std::string ROOT = "test_public";
const std::string GET_CSS = "GET /style.css HTTP/1.1\r\nHost: localhost\r\n\r\n";
const std::string GET_BIG = "GET /big.bin HTTP/1.1\r\nHost: localhost\r\n\r\n";

// The event loop, running from the moment it's created until stop() is called
class RunningServer
{
public:
    explicit RunningServer(const std::string &root)
    {
        assert(listener_.bind(0)); // 0: let the system pick a free port
        assert(listener_.listen(128));
        socklen_t length = sizeof(address_);
        assert(::getsockname(listener_.handle(), reinterpret_cast<sockaddr *>(&address_), &length) == 0);
        thread_ = std::thread([this, root]
                              { result_ = runEventLoop(
                                    listener_, root,
                                    [this](const std::string &, const HttpResponse &, Clock::duration)
                                    { ++logged_; },
                                    stop_); });
    }
    ~RunningServer()
    {
        if (thread_.joinable())
        {
            stop();
        }
    }
    RunningServer(const RunningServer &) = delete;
    RunningServer &operator=(const RunningServer &) = delete;

    void askToStop() { stop_ = true; }
    LoopResult stop()
    {
        askToStop();
        thread_.join();
        return result_;
    }
    int logged() const { return logged_; } // how many responses were logged

    bool connect(Socket &visitor) const
    {
        return ::connect(visitor.handle(), reinterpret_cast<const sockaddr *>(&address_), sizeof(address_)) == 0;
    }
    Socket visit() const
    {
        Socket visitor;
        assert(connect(visitor));
        assert(visitor.setReceiveTimeout(10000)); // a server that never answers fails the test instead of hanging it
        return visitor;
    }

private:
    Socket listener_;
    sockaddr_in address_{};
    std::atomic<bool> stop_{false};
    std::atomic<int> logged_{0};
    LoopResult result_ = LoopResult::CouldNotStart;
    std::thread thread_;
};

// A folder with one large file, removed again at the end of the test
struct LargeSite
{
    std::filesystem::path folder = std::filesystem::temp_directory_path() / "mini-server-event-loop-test";
    LargeSite()
    {
        std::filesystem::create_directories(folder);
        std::ofstream(folder / "big.bin", std::ios::binary) << std::string(30000000, 'A'); // more than the system's buffers hold
    }
    ~LargeSite()
    {
        std::error_code ignored;
        std::filesystem::remove_all(folder, ignored);
    }
    LargeSite(const LargeSite &) = delete;
    LargeSite &operator=(const LargeSite &) = delete;
};

// What the server should send for a request
std::string expected(const std::string &request, const std::string &root = ROOT)
{
    return handleRequest(request, root).toString();
}

// Receives until `size` bytes have arrived, or the server closes the connection or stays silent
std::string receive(Socket &visitor, std::size_t size)
{
    std::string all;
    std::string data;
    while (all.size() < size && visitor.receiveSome(data) == IoResult::Done)
    {
        all += data;
    }
    return all;
}

bool isClosed(Socket &visitor)
{
    std::string data;
    return visitor.receiveSome(data) == IoResult::Closed;
}

// Sends one request and checks that the whole answer arrives
bool answers(Socket &visitor)
{
    const std::string answer = expected(GET_CSS);
    return visitor.sendAll(GET_CSS) && receive(visitor, answer.size()) == answer;
}

void testServesVisitors()
{
    RunningServer server(ROOT);
    Socket visitor = server.visit();
    assert(answers(visitor));
    assert(answers(visitor)); // kept alive: the same connection again

    // "Connection: close": the whole answer, then the end
    const std::string closing = "GET /style.css HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n";
    assert(visitor.sendAll(closing));
    assert(receive(visitor, expected(closing).size()) == expected(closing));
    assert(isClosed(visitor));

    assert(server.stop() == LoopResult::StoppedCleanly);
    assert(server.logged() == 3);
}

void testLargeFile()
{
    const LargeSite site;
    RunningServer server(site.folder.string());
    Socket visitor = server.visit();
    const std::string answer = expected(GET_BIG, site.folder.string());
    assert(visitor.sendAll(GET_BIG));
    assert(receive(visitor, answer.size()) == answer);
}

void testNobodyHoldsUpTheOthers()
{
    const LargeSite site;
    std::filesystem::copy_file(ROOT + "/style.css", site.folder / "style.css",
                               std::filesystem::copy_options::overwrite_existing);
    RunningServer server(site.folder.string());

    std::vector<Socket> others;
    for (int i = 0; i < 100; ++i)
    {
        others.push_back(server.visit()); // connects, and never asks for anything
    }
    others.push_back(server.visit());
    assert(others.back().sendAll(GET_BIG)); // asks for a large file, and never reads it
    others.push_back(server.visit());
    assert(others.back().sendAll("GET /style.css HT")); // stops in the middle of a request
    std::this_thread::sleep_for(milliseconds(500));     // long enough for the unread download to fill every buffer

    const std::string answer = expected(GET_CSS, site.folder.string());
    const auto start = Clock::now();
    Socket visitor = server.visit();
    assert(visitor.sendAll(GET_CSS));
    assert(receive(visitor, answer.size()) == answer);
    assert(Clock::now() - start < std::chrono::seconds(2)); // well under the 5 seconds after which the others are dropped
}

void testSleepsWhenIdle()
{
    // Waiting must not use the processor: a loop that keeps spinning would use all of this time
    RunningServer server(ROOT);
    Socket visitor = server.visit();
    assert(answers(visitor));
    const std::clock_t before = std::clock(); // processor time, not time on the clock
    std::this_thread::sleep_for(milliseconds(500));
    const double used = static_cast<double>(std::clock() - before) / CLOCKS_PER_SEC;
    assert(used < 0.25);
}

void testSilentVisitorIsDropped()
{
    RunningServer server(ROOT);
    Socket silent = server.visit();
    Socket active = server.visit();
    const auto start = Clock::now();
    while (!silent.waitReadable(1000)) // readable here means "closed", since nothing was asked for
    {
        assert(Clock::now() - start < std::chrono::seconds(10));
        assert(answers(active));
    }
    assert(isClosed(silent));
    assert(Clock::now() - start > std::chrono::seconds(4)); // but not too early
    assert(answers(active));                               // and a visitor who keeps asking stays
}

void testTooManyVisitors()
{
    // Both ends of every connection are in this program, so it needs more open files than usual
    rlimit files{};
    assert(::getrlimit(RLIMIT_NOFILE, &files) == 0);
    files.rlim_cur = std::min<rlim_t>(files.rlim_max, 4096);
    assert(::setrlimit(RLIMIT_NOFILE, &files) == 0);

    RunningServer server(ROOT);
    std::vector<Socket> visitors;
    for (int i = 0; i < 500; ++i)
    {
        visitors.push_back(server.visit());
    }
    assert(answers(visitors.back())); // the last one that fits
    const auto start = Clock::now();
    Socket extra = server.visit();
    assert(isClosed(extra)); // refused...
    assert(Clock::now() - start < std::chrono::seconds(2)); // ...at once, not dropped later for being silent

    visitors.clear(); // once the others have left, there is room again
    std::this_thread::sleep_for(milliseconds(300));
    Socket next = server.visit();
    assert(answers(next));
}

void testStoppingFinishesDownloads()
{
    const LargeSite site;
    RunningServer server(site.folder.string());
    Socket idle = server.visit();
    Socket visitor = server.visit();
    const std::string answer = expected(GET_BIG, site.folder.string());
    assert(visitor.sendAll(GET_BIG + GET_BIG)); // the second request must not be answered
    std::string received = receive(visitor, 1000000);

    server.askToStop();
    assert(isClosed(idle)); // nothing was being sent to this one
    Socket late;
    assert(!server.connect(late)); // and nobody new gets in

    received += receive(visitor, answer.size() - received.size());
    assert(received == answer); // the rest of the download still arrives
    assert(isClosed(visitor));
    assert(server.stop() == LoopResult::StoppedCleanly);
    assert(server.logged() == 1);
}

void testStoppingWithIdleVisitors()
{
    RunningServer server(ROOT);
    Socket visitor = server.visit();
    assert(answers(visitor));
    const auto start = Clock::now();
    assert(server.stop() == LoopResult::StoppedCleanly);
    assert(Clock::now() - start < std::chrono::seconds(2)); // doesn't wait for idle visitors to time out
}

int main()
{
    testServesVisitors();
    testLargeFile();
    testNobodyHoldsUpTheOthers();
    testSleepsWhenIdle();
    testSilentVisitorIsDropped();
    testTooManyVisitors();
    testStoppingFinishesDownloads();
    testStoppingWithIdleVisitors();

    std::cout << "All tests passed!\n";
    return 0;
}
#else
int main()
{
    std::cout << "Skipped: the event loop exists only on Linux.\n";
    return 0;
}
#endif
