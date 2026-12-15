#pragma once

#include <cassert>
#include <string>

#include "http.h"

// The body exactly as it would be sent, whether it comes from a string or from a file.
// Use this instead of response.body, which is empty when the body is a file.
inline std::string bodyOf(const HttpResponse &response)
{
    std::string sent;
    const bool complete = response.writeBody([&sent](const std::string &piece)
                                             {
                                                 sent += piece;
                                                 return true;
                                             });
    assert(complete);
    return sent;
}
