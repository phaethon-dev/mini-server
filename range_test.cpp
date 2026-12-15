#include <cassert>
#include <iostream>
#include <string>

#include "http.h"
#include "test_helpers.h"

const std::string ROOT = "test_public";
const std::string CSS = "body { color: red; }"; // test_public/style.css, 20 bytes

// --- decideRange on its own -------------------------------------------------

bool isPartial(const RangeDecision &d, std::size_t first, std::size_t last)
{
    return d.result == RangeResult::Partial && d.first == first && d.last == last;
}

bool isIgnored(const RangeDecision &d)
{
    return d.result == RangeResult::Ignore;
}

bool isUnsatisfiable(const RangeDecision &d)
{
    return d.result == RangeResult::Unsatisfiable;
}

void testNormalRanges()
{
    // Positions start at 0 and both ends are included
    assert(isPartial(decideRange("bytes=0-499", 1000), 0, 499));
    assert(isPartial(decideRange("bytes=0-0", 1000), 0, 0));
    assert(isPartial(decideRange("bytes=5-5", 1000), 5, 5));
    assert(isPartial(decideRange("bytes=0-999", 1000), 0, 999));
    assert(isPartial(decideRange("bytes=999-999", 1000), 999, 999));

    // No end: everything from the start to the end of the file
    assert(isPartial(decideRange("bytes=200-", 1000), 200, 999));
    assert(isPartial(decideRange("bytes=999-", 1000), 999, 999));
    assert(isPartial(decideRange("bytes=0-", 1), 0, 0));

    // An end past the file is cut back to the last byte
    assert(isPartial(decideRange("bytes=900-5000", 1000), 900, 999));
    assert(isPartial(decideRange("bytes=0-1000", 1000), 0, 999));
    assert(isPartial(decideRange("bytes=0-99999999999999999999999", 1000), 0, 999));
}

void testSuffixRanges()
{
    // "-N" means the last N bytes
    assert(isPartial(decideRange("bytes=-100", 1000), 900, 999));
    assert(isPartial(decideRange("bytes=-1", 1000), 999, 999));
    assert(isPartial(decideRange("bytes=-1", 1), 0, 0));

    // Asking for more than the whole file gets the whole file, without wrapping around below zero
    assert(isPartial(decideRange("bytes=-1000", 1000), 0, 999));
    assert(isPartial(decideRange("bytes=-5000", 1000), 0, 999));
    assert(isPartial(decideRange("bytes=-99999999999999999999999", 1000), 0, 999));
}

void testUnsatisfiable()
{
    // Starting at or past the end: there is nothing to send
    assert(isUnsatisfiable(decideRange("bytes=1000-", 1000)));
    assert(isUnsatisfiable(decideRange("bytes=1000-2000", 1000)));
    assert(isUnsatisfiable(decideRange("bytes=1-", 1)));
    assert(isUnsatisfiable(decideRange("bytes=99999999999999999999999-", 1000)));

    // The last 0 bytes
    assert(isUnsatisfiable(decideRange("bytes=-0", 1000)));
}

void testBackwardsRanges()
{
    // The standard allows either ignoring these or answering 416; this server answers 416.
    // Either way, it must never be a Partial.
    assert(decideRange("bytes=500-200", 1000).result != RangeResult::Partial);
    assert(decideRange("bytes=6-5", 1000).result != RangeResult::Partial);
    assert(decideRange("bytes=2000-1500", 1000).result != RangeResult::Partial);
}

void testIgnored()
{
    // Not a usable byte range: the whole file is sent
    for (const char *value : {"", "bytes", "bytes=", "bytes=-", "bytes=abc", "bytes=5", "items=0-5", "xbytes=0-5",
                              "bytes=a-", "bytes=-a", "bytes=--5", "bytes=5--9", "bytes=1-2-3",
                              "bytes=+1-5", "bytes= 1-5", "bytes=1x-5", "bytes=1-5x", "bytes=0x1-5"})
    {
        assert(isIgnored(decideRange(value, 1000)));
    }

    // Several ranges at once are allowed to be ignored, and this server does
    assert(isIgnored(decideRange("bytes=0-1,5-9", 1000)));

    // An empty file has no bytes to choose from
    assert(isIgnored(decideRange("bytes=0-", 0)));
    assert(isIgnored(decideRange("bytes=-5", 0)));
}

// --- Through the whole handler ----------------------------------------------

HttpResponse get(const std::string &path, const std::string &extraHeaders = "", const std::string &method = "GET")
{
    return handleRequest(method + " " + path + " HTTP/1.1\r\nHost: localhost\r\n" + extraHeaders + "\r\n", ROOT);
}

std::string header(const HttpResponse &response, const std::string &name)
{
    const auto it = response.headers.find(name);
    return it == response.headers.end() ? "" : it->second;
}

void testPartialContent()
{
    const HttpResponse first = get("/style.css", "Range: bytes=0-4\r\n");
    assert(first.status == 206);
    assert(first.reason == "Partial Content");
    assert(bodyOf(first) == "body ");
    assert(header(first, "Content-Range") == "bytes 0-4/20");
    assert(header(first, "Content-Type") == "text/css");
    assert(first.toString().find("Content-Length: 5\r\n") != std::string::npos);

    const HttpResponse last = get("/style.css", "Range: bytes=-6\r\n");
    assert(last.status == 206);
    assert(bodyOf(last) == "red; }");
    assert(header(last, "Content-Range") == "bytes 14-19/20");

    // A range covering the whole file is still a 206
    const HttpResponse all = get("/style.css", "Range: bytes=0-\r\n");
    assert(all.status == 206);
    assert(bodyOf(all) == CSS);
    assert(header(all, "Content-Range") == "bytes 0-19/20");
}

void testRangeNotSatisfiable()
{
    const HttpResponse response = get("/style.css", "Range: bytes=100-\r\n");
    assert(response.status == 416);
    assert(response.reason == "Range Not Satisfiable");
    assert(header(response, "Content-Range") == "bytes */20");

    // A real error page whose length matches what is sent. Sending the file's length with
    // no body would leave the browser waiting for bytes that never come.
    assert(!response.omitBody);
    assert(header(response, "Content-Type") == "text/html");
    assert(bodyOf(response).find("416") != std::string::npos);
    assert(response.headers.count("Last-Modified") == 0);
}

void testIgnoredRangeSendsWholeFile()
{
    const HttpResponse response = get("/style.css", "Range: bytes=abc\r\n");
    assert(response.status == 200);
    assert(bodyOf(response) == CSS);
    assert(response.headers.count("Content-Range") == 0);
}

void testAcceptRanges()
{
    // Every file response advertises that ranges work, so video players allow seeking
    assert(header(get("/style.css"), "Accept-Ranges") == "bytes");
    assert(header(get("/style.css", "Range: bytes=0-4\r\n"), "Accept-Ranges") == "bytes");
    assert(header(get("/style.css", "", "HEAD"), "Accept-Ranges") == "bytes");
}

void testHeadIgnoresRange()
{
    // Ranges are defined for GET only
    const HttpResponse response = get("/style.css", "Range: bytes=0-4\r\n", "HEAD");
    assert(response.status == 200);
    assert(response.omitBody);
    assert(response.toString().find("Content-Length: 20\r\n") != std::string::npos);
}

void testNotModifiedBeatsRange()
{
    // If the browser's cached copy is still current, it needs no bytes at all
    const std::string fileDate = header(get("/style.css"), "Last-Modified");
    const HttpResponse response =
        get("/style.css", "If-Modified-Since: " + fileDate + "\r\nRange: bytes=0-4\r\n");
    assert(response.status == 304);
    assert(response.headers.count("Content-Range") == 0);
}

void testIfRange()
{
    const std::string fileDate = header(get("/style.css"), "Last-Modified");
    assert(!fileDate.empty());

    // Same version as the piece the browser already has: send the range
    const HttpResponse same = get("/style.css", "Range: bytes=0-4\r\nIf-Range: " + fileDate + "\r\n");
    assert(same.status == 206);
    assert(bodyOf(same) == "body ");

    // Anything else: send the whole file, so pieces of two versions are never joined
    for (const std::string &other : {std::string("Thu, 01 Jan 2015 00:00:00 GMT"),  // the file changed since
                                     std::string("Thu, 01 Jan 2099 00:00:00 GMT"),  // not this version either
                                     std::string("\"abc123\""),                     // an ETag, which this server does not use
                                     std::string("yesterday")})
    {
        const HttpResponse response = get("/style.css", "Range: bytes=0-4\r\nIf-Range: " + other + "\r\n");
        assert(response.status == 200);
        assert(bodyOf(response) == CSS);
        assert(response.headers.count("Content-Range") == 0);
    }

    // If-Range never turns a request without Range into a partial one
    const HttpResponse noRange = get("/style.css", "If-Range: " + fileDate + "\r\n");
    assert(noRange.status == 200);
}

int main()
{
    testNormalRanges();
    testSuffixRanges();
    testUnsatisfiable();
    testBackwardsRanges();
    testIgnored();

    testPartialContent();
    testRangeNotSatisfiable();
    testIgnoredRangeSendsWholeFile();
    testAcceptRanges();
    testHeadIgnoresRange();
    testNotModifiedBeatsRange();
    testIfRange();

    std::cout << "All tests passed!\n";
    return 0;
}
