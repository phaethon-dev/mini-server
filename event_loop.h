#pragma once

#ifdef __linux__
#include <atomic>
#include <string>
#include "connection.h"
#include "socket.h"

// Serves every visitor from this one thread, until stop becomes true. Returns false if it couldn't start.
bool runEventLoop(Socket &listener, const std::string &root, const ResponseLogger &logger,
                  const std::atomic<bool> &stop);
#endif
