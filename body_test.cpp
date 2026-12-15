#include <algorithm>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "http.h"
#include "test_helpers.h"

const std::size_t PIECE = 64 * 1024; // the largest piece writeBody may hand out

// A file that exists only while one test is running
class TemporaryFile
{
public:
    explicit TemporaryFile(const std::string &content)
        : path_(std::filesystem::temp_directory_path() / "mini-server-body-test.bin")
    {
        std::ofstream(path_, std::ios::binary) << content;
    }
    ~TemporaryFile()
    {
        std::error_code ignored;
        std::filesystem::remove(path_, ignored);
    }
    TemporaryFile(const TemporaryFile &) = delete;
    TemporaryFile &operator=(const TemporaryFile &) = delete;

    const std::filesystem::path &path() const { return path_; }

private:
    std::filesystem::path path_;
};

// Content that differs from place to place, so a wrong or repeated piece can't go unnoticed
std::string patternOf(std::size_t size)
{
    std::string content(size, '\0');
    for (std::size_t i = 0; i < size; ++i)
    {
        content[i] = static_cast<char>((i * 131 + i / 977) & 255);
    }
    return content;
}

HttpResponse fileResponse(const std::filesystem::path &path, std::size_t first, std::size_t length)
{
    HttpResponse response;
    response.file = FileBody{path, first, length};
    return response;
}

void testFileSizesAroundOnePiece()
{
    for (std::size_t size : {std::size_t(0), std::size_t(1), PIECE - 1, PIECE, PIECE + 1, 2 * PIECE, 3 * PIECE + 17})
    {
        const std::string content = patternOf(size);
        const TemporaryFile file(content);
        const HttpResponse response = fileResponse(file.path(), 0, size);
        assert(response.contentLength() == size);
        assert(bodyOf(response) == content);
        assert(response.toString() == response.headerText() + content); // toString sends files too
    }
}

void testPartOfAFile()
{
    const std::string content = patternOf(3 * PIECE);
    const TemporaryFile file(content);
    assert(bodyOf(fileResponse(file.path(), 5, 10)) == content.substr(5, 10));
    assert(bodyOf(fileResponse(file.path(), PIECE - 3, PIECE + 6)) == content.substr(PIECE - 3, PIECE + 6));
    assert(bodyOf(fileResponse(file.path(), content.size() - 1, 1)) == content.substr(content.size() - 1));
}

void testPiecesStaySmall()
{
    // The reason files are sent this way: memory use must not grow with the file
    const TemporaryFile file(patternOf(5 * PIECE));
    std::size_t largest = 0;
    const bool complete = fileResponse(file.path(), 0, 5 * PIECE).writeBody([&largest](const std::string &piece)
                                                                            {
                                                                                largest = std::max(largest, piece.size());
                                                                                return true;
                                                                            });
    assert(complete);
    assert(largest <= PIECE);
}

void testIncompleteFilesAreReported()
{
    // The headers have already promised a length, so the caller must hear about it and close the connection
    const auto accept = [](const std::string &)
    { return true; };
    const TemporaryFile file(std::string(100, 'x'));
    assert(!fileResponse(file.path(), 0, 200).writeBody(accept));        // shorter than promised
    assert(!fileResponse(file.path(), 500, 10).writeBody(accept));       // starts past the end
    assert(!fileResponse("no-such-file.bin", 0, 10).writeBody(accept));  // not there at all
}

void testStopsWhenSendingFails()
{
    // A visitor who hangs up: stop at once instead of reading the rest of the file
    const TemporaryFile file(patternOf(5 * PIECE));
    int calls = 0;
    assert(!fileResponse(file.path(), 0, 5 * PIECE).writeBody([&calls](const std::string &)
                                                              { return ++calls < 2; }));
    assert(calls == 2);

    HttpResponse text;
    text.body = "hello";
    assert(!text.writeBody([](const std::string &)
                           { return false; }));
}

void testOmitBody()
{
    // HEAD and 304: the real length in the headers, and no body
    const TemporaryFile file(std::string(100, 'x'));
    HttpResponse response = fileResponse(file.path(), 0, 100);
    response.omitBody = true;
    assert(bodyOf(response).empty());
    assert(response.toString() == response.headerText());
    assert(response.headerText().find("Content-Length: 100\r\n") != std::string::npos);
}

void testHandlerDoesNotLoadFiles()
{
    const HttpResponse response =
        handleRequest("GET /style.css HTTP/1.1\r\nHost: localhost\r\n\r\n", "test_public");
    assert(response.status == 200);
    assert(response.file.has_value());
    assert(response.body.empty());
    assert(bodyOf(response) == "body { color: red; }");
}

int main()
{
    testFileSizesAroundOnePiece();
    testPartOfAFile();
    testPiecesStaySmall();
    testIncompleteFilesAreReported();
    testStopsWhenSendingFails();
    testOmitBody();
    testHandlerDoesNotLoadFiles();

    std::cout << "All tests passed!\n";
    return 0;
}
