#include <cassert>
#include <iostream>
#include <string>

#include "http.h"

int main()
{
    assert(mimeTypeFor("/.html") == "application/octet-stream"); // hidden file, no extension
    assert(mimeTypeFor("/.hidden") == "application/octet-stream");
    assert(mimeTypeFor("/docs/.html") == "application/octet-stream"); // hidden file in a folder
    assert(mimeTypeFor("/.config.txt") == "text/plain");              // hidden file WITH an extension
    assert(mimeTypeFor("/script.js") == "text/javascript");           // current standard for JavaScript MIME type

    assert(mimeTypeFor("/index.html") == "text/html");
    assert(mimeTypeFor("/images/Photo.PNG") == "image/png");              // case-insensitive
    assert(mimeTypeFor("/archive.tar.gz") == "application/octet-stream"); // last dot wins
    assert(mimeTypeFor("/README") == "application/octet-stream");         // no extension
    assert(mimeTypeFor("/file.") == "application/octet-stream");          // dot with nothing after
    assert(mimeTypeFor("/folder.v2/file") == "application/octet-stream"); // dot in a folder name
    assert(mimeTypeFor("/folder.v2/file.txt") == "text/plain");

    // Newer image formats, icons, fonts, media, and JavaScript modules
    assert(mimeTypeFor("/images/logo.svg") == "image/svg+xml");
    assert(mimeTypeFor("/images/art.webp") == "image/webp");
    assert(mimeTypeFor("/images/art.avif") == "image/avif");
    assert(mimeTypeFor("/favicon.ico") == "image/x-icon");
    assert(mimeTypeFor("/fonts/title.woff2") == "font/woff2");
    assert(mimeTypeFor("/fonts/title.woff") == "font/woff");
    assert(mimeTypeFor("/media/clip.mp4") == "video/mp4");
    assert(mimeTypeFor("/media/clip.webm") == "video/webm");
    assert(mimeTypeFor("/media/song.mp3") == "audio/mpeg");
    assert(mimeTypeFor("/js/module.mjs") == "text/javascript");

    // The new types are case-insensitive too
    assert(mimeTypeFor("/Logo.SVG") == "image/svg+xml");
    assert(mimeTypeFor("/Art.WebP") == "image/webp");
    assert(mimeTypeFor("/Font.WOFF2") == "font/woff2");

    // Only exact extensions match: lookalikes stay unknown
    assert(mimeTypeFor("/file.webp2") == "application/octet-stream");
    assert(mimeTypeFor("/file.svgz") == "application/octet-stream");
    assert(mimeTypeFor("/file.woff3") == "application/octet-stream");
    assert(mimeTypeFor("/file.mp") == "application/octet-stream");
    assert(mimeTypeFor("/file.webm.bak") == "application/octet-stream"); // last dot wins
    assert(mimeTypeFor("/clip.mp4/readme") == "application/octet-stream"); // dot in a folder name

    HttpResponse ok = okResponse(std::string("a\0b", 3), "image/png");
    assert(ok.status == 200 && ok.reason == "OK");
    assert(ok.headers.at("Content-Type") == "image/png");
    assert(ok.body == std::string("a\0b", 3)); // binary body kept exactly

    std::cout << "All tests passed!\n";
    return 0;
}