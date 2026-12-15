#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <ctime>
#include <cstddef>
#include <functional>
#include <fstream>

struct HttpRequest
{
    std::string method;                         // "GET"
    std::string path;                           // "/index.html"
    std::string version;                        // "HTTP/1.1"
    std::map<std::string, std::string> headers; // "host" -> "localhost:8080", ...
};

// Part of a file on disk, sent in pieces instead of being loaded into memory
struct FileBody
{
    std::filesystem::path path;
    std::size_t first = 0;  // where to start reading
    std::size_t length = 0; // how many bytes to send
};

struct HttpResponse
{
    bool omitBody = false;
    int status = 200;
    std::string reason = "OK";
    std::map<std::string, std::string> headers;
    std::string body;

    std::optional<FileBody> file; // if set, the body comes from here instead of from body

    std::string toString() const;
    std::size_t contentLength() const; // the size of the body, wherever it comes from
    std::string headerText() const;    // status line, headers, and the blank line

    // Hands the body to sendPiece, one piece at a time. Returns false if it couldn't all be read or sent.
    bool writeBody(const std::function<bool(const std::string &piece)> &sendPiece) const;
};

// Reads a response's body one piece at a time, remembering its place between calls
class BodyReader
{
public:
    explicit BodyReader(const HttpResponse &response);

    // Puts the next piece in `piece`, or leaves it empty when the body is finished.
    // Returns false if the file couldn't be read.
    bool next(std::string &piece);

private:
    std::ifstream input_;
    std::size_t remaining_ = 0; // bytes of the file still to read
    std::string text_;          // a body that isn't a file
    bool failed_ = false;
};

enum class RangeResult
{
    Ignore,       // no usable range: send the whole file (200)
    Partial,      // send bytes first..last (206)
    Unsatisfiable // starts past the end of the file (416)
};

struct RangeDecision
{
    RangeResult result = RangeResult::Ignore;
    std::size_t first = 0; // only meaningful for Partial
    std::size_t last = 0;  // included in the range
};

RangeDecision decideRange(const std::string &value, std::size_t fileSize);

std::optional<HttpRequest> parseHttpRequest(const std::string &raw);

// Named wrappers, so calling code reads clearly
HttpResponse okResponse(const std::string &body, const std::string &contentType);
HttpResponse badRequest();       // 400
HttpResponse notFound();         // 404
HttpResponse methodNotAllowed(); // 405
std::optional<std::string> percentDecode(const std::string &input);
std::optional<std::filesystem::path> resolvePath(const std::filesystem::path &root, const std::string &urlPath);
bool responseKeepsAlive(const HttpResponse &response);
HttpResponse handleRequest(const std::string &raw, const std::string &documentRoot);
std::string formatHttpDate(std::time_t time); // formatHttpDate(0) == "Thu, 01 Jan 1970 00:00:00 GMT"
std::string formatLogTime(std::time_t time);  // formatLogTime(0) == "1970-01-01T00:00:00Z"
// parseHttpDate("Thu, 01 Jan 1970 00:00:00 GMT") == 0
// parseHttpDate("garbage") == std::nullopt
std::optional<std::time_t> parseHttpDate(const std::string &text);

// General builders
HttpResponse makeResponse(int status, const std::string &reason,
                          const std::string &contentType, const std::string &body);
HttpResponse makeErrorResponse(int status, const std::string &reason);

// Returns the MIME type for a given file path, based on its extension.
std::string mimeTypeFor(const std::string &path);
