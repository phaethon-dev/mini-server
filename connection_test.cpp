#include <algorithm>
#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "connection.h"

const std::string ROOT = "test_public";
const std::string GET_CSS = "GET /style.css HTTP/1.1\r\nHost: localhost\r\n\r\n";
const std::string CSS = "body { color: red; }"; // test_public/style.css

// What the thread pool server would send for one request
std::string expected(const std::string &request)
{
    return handleRequest(request, ROOT).toString();
}

// Takes everything the connection wants to send, at most `step` bytes at a time
std::string drain(Connection &connection, std::size_t step = 1000000)
{
    std::string all;
    while (!connection.output().empty())
    {
        const std::string part = connection.output().substr(0, step);
        all += part;
        connection.sent(part.size());
    }
    return all;
}

std::size_t countOf(const std::string &text, const std::string &word)
{
    std::size_t count = 0;
    for (std::size_t at = text.find(word); at != std::string::npos; at = text.find(word, at + word.size()))
    {
        ++count;
    }
    return count;
}

void testOneRequest()
{
    Connection connection(ROOT);
    assert(connection.output().empty()); // nothing to say until the visitor asks
    assert(!connection.finished());

    connection.receive(GET_CSS);
    assert(drain(connection) == expected(GET_CSS));
    assert(!connection.finished()); // keep-alive: waiting for the next request

    connection.receive(GET_CSS);
    assert(drain(connection) == expected(GET_CSS));
}

void testOneByteAtATime()
{
    // Arriving one byte at a time, and sent one byte at a time: the same answer
    Connection connection(ROOT);
    for (std::size_t i = 0; i < GET_CSS.size(); ++i)
    {
        assert(connection.output().empty()); // no answer before the request is complete
        connection.receive(GET_CSS.substr(i, 1));
    }
    assert(drain(connection, 1) == expected(GET_CSS));
    assert(!connection.finished());
}

void testPipelining()
{
    // Three requests at once, with the fourth cut off in the middle
    Connection connection(ROOT);
    const std::string getIndex = "GET / HTTP/1.1\r\nHost: localhost\r\n\r\n";
    connection.receive(GET_CSS + getIndex + GET_CSS + GET_CSS.substr(0, 10));
    assert(drain(connection, 7) == expected(GET_CSS) + expected(getIndex) + expected(GET_CSS)); // in order
    assert(!connection.finished());

    connection.receive(GET_CSS.substr(10));
    assert(drain(connection) == expected(GET_CSS));
}

void testWhenToClose()
{
    // The visitor asks: finished only once the whole answer has been sent
    const std::string closing = "GET /style.css HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n";
    Connection asked(ROOT);
    asked.receive(closing + GET_CSS);
    assert(!asked.finished());
    assert(drain(asked) == expected(closing)); // and the request after it is not answered
    assert(asked.finished());

    // A malformed request: answer 400, then close
    Connection malformed(ROOT);
    malformed.receive("nonsense\r\n\r\n" + GET_CSS);
    const std::string answer = drain(malformed);
    assert(answer == expected("nonsense\r\n\r\n"));
    assert(malformed.finished());

    // Bytes that arrive after the end change nothing
    malformed.receive(GET_CSS);
    assert(malformed.output().empty());
    assert(malformed.finished());
}

void testRequestLimit()
{
    // 100 requests on one connection, and the last answer says so
    Connection connection(ROOT);
    std::string all;
    for (int i = 0; i < 100; ++i)
    {
        assert(!connection.finished());
        connection.receive(GET_CSS);
        all += drain(connection);
    }
    assert(connection.finished());
    assert(countOf(all, "HTTP/1.1 200 OK\r\n") == 100);
    assert(countOf(all, "Connection: keep-alive\r\n") == 99);
    assert(countOf(all, "Connection: close\r\n") == 1);
}

void testHeadersTooLarge()
{
    Connection connection(ROOT);
    connection.receive("GET / HTTP/1.1\r\nX-Filler: " + std::string(8000, 'a'));
    assert(!connection.finished()); // large, but still allowed
    connection.receive(std::string(1000, 'a'));
    assert(connection.finished()); // too large, and still no blank line
    assert(connection.output().empty());
}

void testHeadHasNoBody()
{
    const std::string head = "HEAD /style.css HTTP/1.1\r\nHost: localhost\r\n\r\n";
    Connection connection(ROOT);
    connection.receive(head + GET_CSS);
    assert(drain(connection) == expected(head) + expected(GET_CSS));
    assert(countOf(expected(head), CSS) == 0);
}

// A folder with one large file, removed again at the end of the test
struct TemporarySite
{
    std::filesystem::path folder = std::filesystem::temp_directory_path() / "mini-server-connection-test";
    std::filesystem::path file = folder / "big.bin";
    explicit TemporarySite(std::size_t size)
    {
        std::filesystem::create_directories(folder);
        std::ofstream(file, std::ios::binary) << std::string(size, 'A');
    }
    ~TemporarySite()
    {
        std::error_code ignored;
        std::filesystem::remove_all(folder, ignored);
    }
    TemporarySite(const TemporarySite &) = delete;
    TemporarySite &operator=(const TemporarySite &) = delete;
};

const std::string GET_BIG = "GET /big.bin HTTP/1.1\r\nHost: localhost\r\n\r\n";

void testLargeFileStaysInPieces()
{
    const std::size_t size = 1000000;
    const TemporarySite site(size);
    Connection connection(site.folder.string());
    connection.receive(GET_BIG);

    std::size_t total = 0;
    std::size_t largest = 0;
    while (!connection.output().empty())
    {
        largest = std::max(largest, connection.output().size());
        total += connection.output().size();
        connection.sent(connection.output().size());
    }
    assert(total > size); // the file and its headers
    assert(largest <= 64 * 1024);
    assert(!connection.finished());
}

void testFileShortenedWhileSending()
{
    // The promised length can't be kept, so nothing may follow on this connection
    const TemporarySite site(1000000);
    Connection connection(site.folder.string());
    connection.receive(GET_BIG + GET_BIG);
    connection.sent(connection.output().size()); // the headers are gone
    std::filesystem::resize_file(site.file, 100000);

    const std::string rest = drain(connection);
    assert(connection.finished());
    assert(rest.find("HTTP/1.1") == std::string::npos); // no second response inside the file
}

void testFinishAndClose()
{
    // Nothing is being sent: close straight away
    Connection idle(ROOT);
    idle.finishAndClose();
    assert(idle.finished());

    // The same after a complete response on a kept-alive connection
    Connection answered(ROOT);
    answered.receive(GET_CSS);
    drain(answered);
    assert(!answered.finished());
    answered.finishAndClose();
    assert(answered.finished());

    // Halfway through a response: send the rest of it, but don't start the next one
    Connection busy(ROOT);
    busy.receive(GET_CSS + GET_CSS);
    const std::string start = busy.output().substr(0, 10);
    busy.sent(start.size());
    busy.finishAndClose();
    assert(!busy.finished());
    assert(start + drain(busy) == expected(GET_CSS));
    assert(busy.finished());
}

void testLogger()
{
    // Called once for each response, and only after its last byte has been sent
    std::string log;
    Connection connection(ROOT, [&log](const std::string &request, const HttpResponse &response,
                                       std::chrono::steady_clock::duration elapsed)
                          {
                              assert(elapsed >= std::chrono::steady_clock::duration::zero());
                              log += request.substr(0, request.find(" HTTP")) + " " + std::to_string(response.status) + "\n"; });
    connection.receive(GET_CSS + "GET /missing HTTP/1.1\r\nHost: localhost\r\n\r\n");
    assert(log.empty());
    const std::size_t firstSize = expected(GET_CSS).size();
    for (std::size_t i = 1; i < firstSize; ++i)
    {
        connection.sent(1);
    }
    assert(log.empty()); // one byte is still to go
    connection.sent(1);
    assert(log == "GET /style.css 200\n");
    drain(connection);
    assert(log == "GET /style.css 200\nGET /missing 404\n");
}

int main()
{
    testOneRequest();
    testOneByteAtATime();
    testPipelining();
    testWhenToClose();
    testRequestLimit();
    testHeadersTooLarge();
    testHeadHasNoBody();
    testLargeFileStaysInPieces();
    testFileShortenedWhileSending();
    testFinishAndClose();
    testLogger();

    std::cout << "All tests passed!\n";
    return 0;
}
