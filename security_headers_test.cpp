#include <cassert>
#include <iostream>
#include <string>

#include "http.h"

const std::string ROOT = "test_public";

// Sends one request through the whole handler, the way server.cpp does
HttpResponse send(const std::string &method, const std::string &path, const std::string &extraHeaders = "")
{
    return handleRequest(method + " " + path + " HTTP/1.1\r\nHost: localhost\r\n" + extraHeaders + "\r\n", ROOT);
}

// True if the bytes sent to the browser contain exactly this header line
bool sends(const HttpResponse &response, const std::string &headerLine)
{
    const std::string output = response.toString();
    const std::string headers = output.substr(0, output.find("\r\n\r\n") + 2);
    return headers.find("\r\n" + headerLine + "\r\n") != std::string::npos;
}

// The two headers that belong on every response, whatever it is
bool hasCommonHeaders(const HttpResponse &response)
{
    return sends(response, "X-Content-Type-Options: nosniff") && sends(response, "X-Frame-Options: DENY");
}

bool hasPolicy(const HttpResponse &response)
{
    return response.headers.count("Content-Security-Policy") > 0;
}

void testEveryStatus()
{
    const HttpResponse ok = send("GET", "/index.html");
    assert(ok.status == 200);
    assert(hasCommonHeaders(ok));

    const HttpResponse unchanged = send("GET", "/index.html", "If-Modified-Since: " + ok.headers.at("Last-Modified") + "\r\n");
    assert(unchanged.status == 304);
    assert(hasCommonHeaders(unchanged));

    const HttpResponse malformed = send("GET", "/%zz");
    assert(malformed.status == 400);
    assert(hasCommonHeaders(malformed));

    const HttpResponse missing = send("GET", "/no-such-file.html");
    assert(missing.status == 404);
    assert(hasCommonHeaders(missing));

    const HttpResponse wrongMethod = send("POST", "/index.html");
    assert(wrongMethod.status == 405);
    assert(hasCommonHeaders(wrongMethod));

    // server.cpp builds its 500 this way, without going through handleRequest
    assert(hasCommonHeaders(makeErrorResponse(500, "Internal Server Error")));
}

void testHead()
{
    // HEAD must describe exactly what GET would send
    const HttpResponse head = send("HEAD", "/index.html");
    assert(head.status == 200);
    assert(head.omitBody);
    assert(hasCommonHeaders(head));
}

void testSvg()
{
    // Upper case too: the policy must follow the content type, not the spelling of the file name
    for (const char *name : {"logo.svg", "LOGO.SVG"})
    {
        const HttpResponse svg = okResponse("<svg></svg>", mimeTypeFor(name));
        assert(sends(svg, "Content-Type: image/svg+xml"));
        assert(sends(svg, "Content-Security-Policy: script-src 'none'"));
        assert(hasCommonHeaders(svg)); // in addition to the other two, not instead of them
    }
}

void testPolicyIsOnlyForSvg()
{
    // On a page, this policy would switch off all of the site's own JavaScript
    for (const char *name : {"index.html", "app.js", "style.css", "photo.png", "notes.txt", "unknown.xyz"})
    {
        const HttpResponse response = okResponse("x", mimeTypeFor(name));
        assert(!hasPolicy(response));
        assert(hasCommonHeaders(response));
    }
    assert(!hasPolicy(notFound()));
}

int main()
{
    testEveryStatus();
    testHead();
    testSvg();
    testPolicyIsOnlyForSvg();

    std::cout << "All tests passed!\n";
    return 0;
}
