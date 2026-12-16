#pragma once

#include <string>
#include <optional>
#include <cstddef>
#include <chrono>
#include <functional>
#include "http.h"

using ResponseLogger = std::function<void(const std::string &request, const HttpResponse &response,
                                          std::chrono::steady_clock::duration elapsed)>;

// One visitor's conversation with the server, with no sockets in it: bytes go in, bytes come out
class Connection
{
public:
    explicit Connection(std::string root, ResponseLogger logger = nullptr);
    void receive(const std::string &bytes); // these bytes arrived from the visitor
    const std::string &output() const;      // bytes waiting to be sent (empty: nothing to send)
    void sent(std::size_t count);           // the first `count` bytes of output() were sent
    bool finished() const;                  // true: close the connection now
    void finishAndClose();

private:
    void advance();       // get as far as possible without waiting
    bool startResponse(); // answer the next request in input_; false if there isn't a whole one yet

    std::string root_;
    std::string input_;              // received, not used yet
    std::string output_;             // ready to send
    std::optional<BodyReader> body_; // the rest of the response being sent
    int requests_ = 0;
    bool closeAfterResponse_ = false;
    bool finished_ = false;
    ResponseLogger logger_;
    std::string request_;                           // the request that produced the response being sent
    HttpResponse response_;                         // the response being sent
    std::chrono::steady_clock::time_point started_; // when we started sending the response
};
