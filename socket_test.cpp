#include <cassert>
#include <chrono>
#include <iostream>
#include <string>
#include <utility>

#include "socket.h"

#ifdef _WIN32
using socklen_t = int; // what getsockname expects on Windows
#endif

// Two connected sockets on this computer: what one sends, the other receives
struct ConnectedPair
{
    Socket server;
    Socket visitor;
};

ConnectedPair connectedPair()
{
    Socket listener;
    assert(listener.isValid());
    assert(listener.bind(0)); // 0: let the system pick a free port
    assert(listener.listen());

    sockaddr_in address{};
    socklen_t length = sizeof(address);
    assert(::getsockname(listener.handle(), reinterpret_cast<sockaddr *>(&address), &length) == 0);

    Socket visitor;
    assert(::connect(visitor.handle(), reinterpret_cast<const sockaddr *>(&address), sizeof(address)) == 0);
    Socket server = listener.accept();
    assert(server.isValid());
    return {std::move(server), std::move(visitor)};
}

// Waits until something has arrived, then takes it
std::string receiveNow(Socket &socket)
{
    std::string data;
    assert(socket.waitReadable(2000));
    assert(socket.receiveSome(data) == IoResult::Done);
    return data;
}

void testNothingToReceive()
{
    ConnectedPair pair = connectedPair();
    assert(pair.server.setNonBlocking());

    const auto start = std::chrono::steady_clock::now();
    std::string data = "leftover";
    assert(pair.server.receiveSome(data) == IoResult::WouldBlock); // the visitor has sent nothing
    assert(data.empty());
    assert(std::chrono::steady_clock::now() - start < std::chrono::seconds(1)); // and it didn't wait
}

void testBothDirections()
{
    ConnectedPair pair = connectedPair();
    assert(pair.server.setNonBlocking());

    assert(pair.visitor.sendAll(std::string("a\0b", 3))); // NUL bytes survive
    assert(receiveNow(pair.server) == std::string("a\0b", 3));

    std::size_t count = 99;
    assert(pair.server.sendSome("hello", count) == IoResult::Done);
    assert(count == 5);
    assert(receiveNow(pair.visitor) == "hello");
}

void testVisitorLeaves()
{
    ConnectedPair pair = connectedPair();
    assert(pair.server.setNonBlocking());
    assert(pair.visitor.sendAll("bye"));
    pair.visitor.close();

    assert(receiveNow(pair.server) == "bye"); // what was sent first still arrives
    assert(pair.server.waitReadable(2000));
    std::string data;
    assert(pair.server.receiveSome(data) == IoResult::Closed);
    assert(data.empty());
}

void testVisitorStopsReading()
{
    // The visitor receives nothing, so the system's buffers fill up, and sending must report that
    ConnectedPair pair = connectedPair();
    assert(pair.server.setNonBlocking());
    const std::string piece(64 * 1024, 'x');

    std::size_t total = 0;
    std::size_t count = 0;
    IoResult result = IoResult::Done;
    while ((result = pair.server.sendSome(piece, count)) == IoResult::Done)
    {
        total += count;
        assert(total < 1000 * piece.size()); // 64 MB: far more than any buffer holds
    }
    assert(result == IoResult::WouldBlock);
    assert(count == 0);

    // Once the visitor reads again, everything that was accepted arrives, and there is room for more
    std::size_t received = 0;
    while (received < total)
    {
        received += receiveNow(pair.visitor).size();
    }
    assert(received == total);
    assert(pair.server.sendSome(piece, count) == IoResult::Done);
    assert(count > 0);
}

void testNobodyToAccept()
{
    Socket listener;
    assert(listener.bind(0));
    assert(listener.listen());
    assert(listener.setNonBlocking());
    assert(!listener.accept().isValid()); // returns at once instead of waiting for a visitor
}

int main()
{
    WinsockSession session;
    assert(session.isInitialized());

    testNothingToReceive();
    testBothDirections();
    testVisitorLeaves();
    testVisitorStopsReading();
    testNobodyToAccept();

    std::cout << "All tests passed!\n";
    return 0;
}
