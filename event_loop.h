#pragma once

#ifdef __linux__
#include <atomic>
#include <string>
#include "connection.h"
#include "socket.h"

// How the event loop ended
enum class LoopResult
{
    CouldNotStart,
    StoppedCleanly,
    TimedOut // some visitors were cut off
};

// Serves every visitor from this one thread, until stop becomes true.
LoopResult runEventLoop(Socket &listener, const std::string &root, const ResponseLogger &logger,
                        const std::atomic<bool> &stop);
#endif
