#include <utility>
#include <exception>
#include <iostream>
#include "connection.h"

const std::size_t MAX_REQUEST_BYTES = 8192;
const std::size_t MAX_REQUESTS = 100;

Connection::Connection(std::string root, ResponseLogger logger) : root_(std::move(root)), logger_(logger)
{
}

void Connection::receive(const std::string &bytes)
{
    input_ += bytes;
    advance();
}

const std::string &Connection::output() const
{
    return output_;
}

void Connection::sent(std::size_t count)
{
    output_.erase(0, count);
    advance();
}

bool Connection::finished() const
{
    return finished_;
}

void Connection::advance()
{
    while (!finished_ && output_.empty())
    {
        if (body_)
        {
            std::string piece;
            if (!body_->next(piece))
            {
                finished_ = true;
                return;
            }
            if (!piece.empty())
            {
                output_ += piece;
                return;
            }
            body_.reset();
            if (logger_)
            {
                logger_(request_, response_, std::chrono::steady_clock::now() - started_);
            }
            if (closeAfterResponse_)
            {
                finished_ = true;
                return;
            }
        }
        if (!startResponse())
        {
            return;
        }
    }
}

bool Connection::startResponse()
{
    // 1. Is there a whole request in input_ yet?
    const std::size_t end = input_.find("\r\n\r\n");
    if (end == std::string::npos)
    {
        // if input_ has reached 8192 bytes, the request is too large: set finished_
        if (input_.size() >= MAX_REQUEST_BYTES)
        {
            finished_ = true;
        }
        return false; // wait for more bytes
    }
    // 2. Cut that request out, and leave whatever follows it for next time
    request_ = input_.substr(0, end + 4);
    input_.erase(0, end + 4);
    // 3. Make the response
    started_ = std::chrono::steady_clock::now();
    try
    {
        response_ = handleRequest(request_, root_);
    }
    catch (const std::exception &e)
    {
        std::cerr << "Exception while handling a request: " << e.what() << std::endl;
        response_ = makeErrorResponse(500, "Internal Server Error");
        response_.headers["Connection"] = "close";
    }
    requests_++;
    if (requests_ == MAX_REQUESTS)
    {
        response_.headers["Connection"] = "close";
    }
    // 4. Remember what to do once it has been sent
    closeAfterResponse_ = !responseKeepsAlive(response_);
    // 5. Headers first; advance() gets the body from body_ afterwards
    output_ = response_.headerText();
    body_.emplace(response_);
    return true;
}

void Connection::finishAndClose(){
    closeAfterResponse_ = true;
    if(!body_.has_value()){
        finished_ = true;
    }
}
