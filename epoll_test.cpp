#include <iostream>

#ifdef __linux__
#include <cassert>
#include <chrono>
#include <string>
#include <utility>
#include <vector>

#include "epoll.h"

// Two connected sockets on this computer: what one sends, the other receives
struct ConnectedPair
{
    Socket server;
    Socket visitor;
};

ConnectedPair connectedPair()
{
    Socket listener;
    assert(listener.bind(0)); // 0: let the system pick a free port
    assert(listener.listen());

    sockaddr_in address{};
    socklen_t length = sizeof(address);
    assert(::getsockname(listener.handle(), reinterpret_cast<sockaddr *>(&address), &length) == 0);

    Socket visitor;
    assert(::connect(visitor.handle(), reinterpret_cast<const sockaddr *>(&address), sizeof(address)) == 0);
    Socket server = listener.accept();
    assert(server.isValid());
    assert(server.setNonBlocking());
    return {std::move(server), std::move(visitor)};
}

void testNothingReady()
{
    Epoll epoll;
    assert(epoll.isValid());
    ConnectedPair pair = connectedPair();
    assert(epoll.add(pair.server.handle(), true, false));

    const auto start = std::chrono::steady_clock::now();
    assert(epoll.wait(100).empty()); // the visitor has sent nothing
    const auto waited = std::chrono::steady_clock::now() - start;
    assert(waited >= std::chrono::milliseconds(90)); // it slept instead of returning at once
    assert(waited < std::chrono::seconds(2));
}

void testOnlyTheReadyOne()
{
    // Three visitors are watched, and only the second one says something
    Epoll epoll;
    ConnectedPair a = connectedPair();
    ConnectedPair b = connectedPair();
    ConnectedPair c = connectedPair();
    assert(epoll.add(a.server.handle(), true, false));
    assert(epoll.add(b.server.handle(), true, false));
    assert(epoll.add(c.server.handle(), true, false));

    assert(b.visitor.sendAll("hello"));
    std::vector<ReadySocket> ready = epoll.wait(2000);
    assert(ready.size() == 1);
    assert(ready[0].socket == b.server.handle());
    assert(ready[0].canRead);
    assert(!ready[0].canWrite); // not asked for, so not reported

    // It is reported again until the data has been taken
    assert(epoll.wait(2000).size() == 1);
    std::string data;
    assert(b.server.receiveSome(data) == IoResult::Done);
    assert(data == "hello");
    assert(epoll.wait(50).empty());

    // Two of them at once: both are reported
    assert(a.visitor.sendAll("one"));
    assert(c.visitor.sendAll("two"));
    assert(a.server.waitReadable(2000));
    assert(c.server.waitReadable(2000));
    ready = epoll.wait(2000);
    assert(ready.size() == 2);
    assert(ready[0].socket != ready[1].socket);
    assert(ready[0].socket != b.server.handle());
    assert(ready[1].socket != b.server.handle());
}

void testWritingAndChanging()
{
    Epoll epoll;
    ConnectedPair pair = connectedPair();
    assert(epoll.add(pair.server.handle(), false, true));
    std::vector<ReadySocket> ready = epoll.wait(2000);
    assert(ready.size() == 1); // there is room to send
    assert(ready[0].canWrite);
    assert(!ready[0].canRead);

    // Fill the buffers: now there is no room
    const std::string piece(64 * 1024, 'x');
    std::size_t count = 0;
    while (pair.server.sendSome(piece, count) == IoResult::Done)
    {
    }
    assert(epoll.wait(50).empty());

    // Watch for reading instead
    assert(epoll.change(pair.server.handle(), true, false));
    assert(epoll.wait(50).empty());
    assert(pair.visitor.sendAll("hi"));
    ready = epoll.wait(2000);
    assert(ready.size() == 1);
    assert(ready[0].canRead);
    assert(!ready[0].canWrite);
}

void testVisitorLeaves()
{
    // Leaving counts as readable, so that receiveSome gets to report it
    Epoll epoll;
    ConnectedPair pair = connectedPair();
    assert(epoll.add(pair.server.handle(), true, false));
    pair.visitor.close();
    const std::vector<ReadySocket> ready = epoll.wait(2000);
    assert(ready.size() == 1);
    assert(ready[0].canRead);
    std::string data;
    assert(pair.server.receiveSome(data) == IoResult::Closed);
}

void testBrokenConnection()
{
    // The visitor resets the connection while the server only wants to write: report it, don't hide it
    Epoll epoll;
    ConnectedPair pair = connectedPair();
    const std::string piece(64 * 1024, 'x');
    std::size_t count = 0;
    while (pair.server.sendSome(piece, count) == IoResult::Done)
    {
    }
    assert(epoll.add(pair.server.handle(), false, true));
    pair.visitor.close(); // with unread data waiting, closing sends a reset
    const std::vector<ReadySocket> ready = epoll.wait(2000);
    assert(ready.size() == 1);
    assert(ready[0].canRead);
    assert(ready[0].canWrite);
    assert(pair.server.sendSome(piece, count) == IoResult::Closed);
}

void testClosedSocketIsForgotten()
{
    Epoll epoll;
    ConnectedPair pair = connectedPair();
    assert(epoll.add(pair.server.handle(), true, false));
    assert(!epoll.add(pair.server.handle(), true, false)); // already watched
    assert(pair.visitor.sendAll("hello"));
    const SocketHandle handle = pair.server.handle();
    pair.server.close(); // closing also stops the watching
    assert(epoll.wait(50).empty());
    assert(!epoll.change(handle, true, false));
}

int main()
{
    testNothingReady();
    testOnlyTheReadyOne();
    testWritingAndChanging();
    testVisitorLeaves();
    testBrokenConnection();
    testClosedSocketIsForgotten();

    std::cout << "All tests passed!\n";
    return 0;
}
#else
int main()
{
    std::cout << "Skipped: epoll exists only on Linux.\n";
    return 0;
}
#endif
