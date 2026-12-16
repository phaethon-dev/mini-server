#ifdef __linux__
#include <unordered_map>
#include <utility>
#include <chrono>
#include "event_loop.h"
#include "epoll.h"
#include "connection.h"

namespace
{
    using Clock = std::chrono::steady_clock;
    constexpr std::chrono::seconds SILENCE_LIMIT{5};  // no bytes moved in either direction
    constexpr std::chrono::seconds REQUEST_LIMIT{10}; // time to send one whole request

    // A visitor is a socket and its connection state
    struct Visitor
    {
        Socket socket;
        Connection connection;
        Clock::time_point lastActivity = Clock::now(); // when bytes last moved, in either direction
        Clock::time_point waitingSince = Clock::now(); // when we started waiting for a request
    };

    using Visitors = std::unordered_map<SocketHandle, Visitor>; // find a visitor by its socket

    void acceptVisitors(Socket &listener, Epoll &epoll, Visitors &visitors, const std::string &root, const ResponseLogger &logger)
    {
        while (true)
        {
            Socket clientSocket = listener.accept();
            if (!clientSocket.isValid())
            {
                return; // nobody else is waiting
            }
            const SocketHandle handle = clientSocket.handle(); // saved, because the socket is moved below
            if (clientSocket.setNonBlocking() && epoll.add(handle, true, false))
            {
                visitors.emplace(handle, Visitor{std::move(clientSocket), Connection(root, logger)});
            }
        }
    }

    bool expired(const Visitor &visitor, Clock::time_point now)
    {
        return now - visitor.lastActivity > SILENCE_LIMIT ||
               (visitor.connection.output().empty() && now - visitor.waitingSince > REQUEST_LIMIT);
    }

    void closeExpired(Visitors &visitors)
    {
        const Clock::time_point now = Clock::now();
        for (auto it = visitors.begin(); it != visitors.end();)
        {
            if (expired(it->second, now))
            {
                it = visitors.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }

    bool serve(Visitor &visitor, Epoll &epoll)
    {
        if (visitor.connection.output().empty())
        {
            std::string data;
            const IoResult result = visitor.socket.receiveSome(data);
            if (result == IoResult::Done)
            {
                visitor.connection.receive(data);
                visitor.lastActivity = Clock::now();
            }
            else if (result == IoResult::Closed)
            {
                return false;
            }
        }
        if (!visitor.connection.output().empty())
        {
            std::size_t sentCount = 0;
            IoResult result = visitor.socket.sendSome(visitor.connection.output(), sentCount);
            if (result == IoResult::Done)
            {
                visitor.connection.sent(sentCount);
                if (visitor.connection.output().empty())
                {
                    visitor.waitingSince = Clock::now();
                }
                visitor.lastActivity = Clock::now();
            }
            else if (result == IoResult::Closed)
            {
                return false;
            }
        }
        if (visitor.connection.finished())
        {
            return false;
        }
        const bool sending = !visitor.connection.output().empty();
        return epoll.change(visitor.socket.handle(), !sending, sending);
    }
}

bool runEventLoop(Socket &listener, const std::string &root, const ResponseLogger &logger,
                  const std::atomic<bool> &stop)
{
    Epoll epoll;
    if (!epoll.isValid() || !listener.setNonBlocking() || !epoll.add(listener.handle(), true, false))
    {
        return false;
    }
    Visitors visitors;
    Clock::time_point nextCheck = Clock::now() + std::chrono::seconds(1);
    while (!stop)
    {
        for (const ReadySocket &ready : epoll.wait(500))
        {
            if (ready.socket == listener.handle())
            {
                acceptVisitors(listener, epoll, visitors, root, logger);
                continue;
            }
            else
            {
                auto it = visitors.find(ready.socket);
                if (it != visitors.end())
                {
                    if (!serve(it->second, epoll))
                    {
                        visitors.erase(it);
                    }
                }
            }
        }
        if (Clock::now() >= nextCheck)
        {
            closeExpired(visitors);
            nextCheck = Clock::now() + std::chrono::seconds(1);
        }
    }
    return true;
}

#endif
