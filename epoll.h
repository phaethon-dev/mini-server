#pragma once

#ifdef __linux__ // epoll exists only on Linux
#include <vector>
#include "socket.h"

// A socket that can be used right now without waiting
struct ReadySocket
{
    SocketHandle socket;
    bool canRead;
    bool canWrite;
};

// Watches many sockets at once, and tells which of them are ready
class Epoll
{
public:
    Epoll();
    ~Epoll();
    Epoll(const Epoll &) = delete;
    Epoll &operator=(const Epoll &) = delete;

    bool isValid() const { return handle_ != -1; }
    bool add(SocketHandle socket, bool wantRead, bool wantWrite);    // start watching
    bool change(SocketHandle socket, bool wantRead, bool wantWrite); // watch for something else
    std::vector<ReadySocket> wait(int milliseconds);                 // empty if nothing became ready in time

private:
    bool control(int operation, SocketHandle socket, bool wantRead, bool wantWrite);
    int handle_ = -1;
};
#endif
