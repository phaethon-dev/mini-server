
#include "epoll.h"
#ifdef __linux__
#include <sys/epoll.h>
#include <unistd.h>

Epoll::Epoll() : handle_(-1)
{
    handle_ = ::epoll_create1(0);
}

Epoll::~Epoll()
{
    if (handle_ != -1)
    {
        ::close(handle_);
    }
}

bool Epoll::add(SocketHandle socket, bool wantRead, bool wantWrite)
{
    return control(EPOLL_CTL_ADD, socket, wantRead, wantWrite);
}

bool Epoll::change(SocketHandle socket, bool wantRead, bool wantWrite)
{
    return control(EPOLL_CTL_MOD, socket, wantRead, wantWrite);
}

std::vector<ReadySocket> Epoll::wait(int milliseconds)
{
    std::vector<ReadySocket> readySockets;
    epoll_event events[64]; // Arbitrary size for the events array
    int numEvents = ::epoll_wait(handle_, events, sizeof(events) / sizeof(events[0]), milliseconds);
    if (numEvents < 0)
    {
        return readySockets; // Return empty vector on error
    }
    for (int i = 0; i < numEvents; ++i)
    {
        ReadySocket ready;
        ready.socket = events[i].data.fd;
        const bool broken = (events[i].events & (EPOLLERR | EPOLLHUP)) != 0;
        ready.canRead = broken || (events[i].events & EPOLLIN) != 0;
        ready.canWrite = broken || (events[i].events & EPOLLOUT) != 0;
        readySockets.push_back(ready);
    }
    return readySockets;
}

bool Epoll::control(int operation, SocketHandle socket, bool wantRead, bool wantWrite)
{
    epoll_event event{};
    event.data.fd = socket;
    event.events = 0;
    if (wantRead)
    {
        event.events |= EPOLLIN;
    }
    if (wantWrite)
    {
        event.events |= EPOLLOUT;
    }
    return ::epoll_ctl(handle_, operation, socket, &event) == 0;
}
#endif
