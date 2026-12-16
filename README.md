# mini-server

[![CI](https://github.com/phaethon-dev/mini-server/actions/workflows/ci.yml/badge.svg)](https://github.com/phaethon-dev/mini-server/actions/workflows/ci.yml)

A small HTTP/1.1 static file server written in C++17 from raw sockets up, with no networking or HTTP libraries. It runs on both Windows and Linux. It parses requests strictly against the HTTP specification, serves files from a folder with the correct content types, and blocks attempts to read files outside that folder.

## Features

- **Strict request parsing** that follows RFC 9112: exactly three request-line parts separated by single spaces, a version matching `HTTP/<digit>.<digit>`, `\r\n` line endings, and a required blank line after the headers.
- **Header validation**: names may contain only letters, digits, and `-`; only spaces and tabs are trimmed from values; control characters and duplicate headers are rejected.
- **Static file serving** from a folder (`public` by default), sent byte for byte so images and other binary files arrive intact. Files are read and sent in 64 KB pieces, so memory use does not grow with the size of the file.
- **Command-line options**: `--port` and `--root` choose the port and the folder to serve, and `--help` prints usage. Invalid values such as `--port 80abc` or `--port 70000` are rejected with a clear message instead of being silently misread.
- **Folder support**: requesting a folder serves its `index.html`.
- **Content types** chosen from the file extension, case-insensitively: HTML, CSS, JavaScript (including `.mjs` modules), JSON, plain text, and PDF; PNG, JPEG, GIF, SVG, WebP, AVIF, and ICO images; WOFF and WOFF2 fonts; MP3 audio; and MP4 and WebM video. Anything else is sent as `application/octet-stream`, which browsers download instead of trying to display.
- **Percent-decoding** of request paths, so `/my%20photo.jpg` serves `my photo.jpg`. Malformed escapes such as `%zz`, an encoded NUL byte (`%00`), and an encoded slash (`%2F`) are rejected with `400 Bad Request`.
- **Path traversal protection** in two independent layers (see below).
- **`GET` and `HEAD`**: a `HEAD` request gets exactly the headers `GET` would, including the real `Content-Length`, but no body, so a client can check whether a file exists and how large it is without downloading it.
- **Browser caching**: every file is sent with a `Last-Modified` date. When a browser asks again with `If-Modified-Since` and the file hasn't changed, the server answers `304 Not Modified` with no body, and the browser reuses its cached copy.
- **Range requests**: a browser can ask for part of a file, such as `Range: bytes=500000-`, and gets `206 Partial Content` with just those bytes, so video and audio can be skipped through without downloading from the start, and a broken download can be resumed. Every file response says `Accept-Ranges: bytes`; a range that starts past the end of the file gets `416 Range Not Satisfiable` along with the real size.
- **Security headers**: every response tells the browser not to guess the content type (`X-Content-Type-Options: nosniff`) and not to let other sites show the page inside a frame (`X-Frame-Options: DENY`). SVG files, which can contain scripts, are also sent with a policy that stops those scripts from running.
- **Clear error responses**: `400 Bad Request`, `404 Not Found`, `405 Method Not Allowed` (with the required `Allow` header), and `500 Internal Server Error`, each with a small HTML page.
- **Robust networking**: requests that arrive in several pieces are reassembled, responses are sent completely even when the socket accepts only part at a time, and request headers are limited to 8 KB.
- **Timeouts**: a client that goes silent for 5 seconds, or takes longer than 10 seconds to send its whole request, is disconnected. The second limit defends against slow-sending attacks such as Slowloris, which send just enough data to keep resetting a simple read timeout.
- **Concurrent clients**: on Linux, one thread serves up to 500 connections at once with an `epoll` event loop, so an idle visitor costs a little memory instead of a whole thread. On Windows, a pool of 32 worker threads serves connections, and up to 64 more wait in a queue for a free worker. Beyond those limits, new connections are refused immediately and logged, so a flood of connections cannot exhaust the server's memory.
- **Keep-alive**: an HTTP/1.1 connection carries up to 100 requests, including several sent back to back in one packet (pipelining), so a browser can load a page and its CSS, JavaScript, and images without reconnecting. The connection closes when the client asks, for HTTP/1.0, after an error, or when a request has a body.
- **Fault isolation**: an unexpected error while handling a request is caught, logged, and answered with `500 Internal Server Error`, while every other connection keeps working.
- **Access log**: one line per request with the time (UTC), request line, status, body bytes sent, and how long the server took, for example `2026-11-28T21:28:14Z "GET /style.css HTTP/1.1" 200 745 0.3ms`. Visitor IP addresses are deliberately not logged.
- **Graceful shutdown**: on `SIGTERM` (what `systemctl stop` sends) or Ctrl+C, the server stops accepting connections, lets requests in progress finish for up to 10 seconds, and logs whether it stopped cleanly.

## Building and running

Requirements: a C++17 compiler and GNU Make. The same Makefile works on both systems and detects which one it is running on.

**Windows.** I use [MSYS2](https://www.msys2.org/) with the UCRT64 toolchain, where Make is called `mingw32-make`.

```
mingw32-make                  # build the server and all test programs
mingw32-make run              # build and run every test program
.\build\windows\server.exe    # start the server
```

**Linux** (tested on Ubuntu under WSL2, with `build-essential` installed):

```
make                          # build the server and all test programs
make run                      # build and run every test program
./build/linux/server          # start the server
```

Each platform builds into its own folder, `build/windows/` or `build/linux/`, so both can be built from the same checkout without overwriting each other. `make clean` deletes the whole `build/` folder.

On Linux, the tests can also be built with sanitizers, which stop with an error the moment a bug happens instead of letting it pass silently. AddressSanitizer and UndefinedBehaviorSanitizer catch out-of-bounds accesses, use of freed memory, and undefined behavior such as signed overflow; ThreadSanitizer catches data races, where two threads use the same memory without a lock. The two kinds cannot be combined in one build, and each combination builds into its own folder (`build/linux-address-undefined/`, `build/linux-thread/`), so switching between them never reuses objects compiled with different flags:

```
make run SANITIZE=address,undefined
make run SANITIZE=thread
```

The MinGW toolchain on Windows does not include the sanitizer libraries, so these builds are Linux only (under WSL2, `wsl make run SANITIZE=thread`).

Start the server from the project folder, then open <http://localhost:8080>. The server serves the demo site in `public/` and writes its access log to standard output. Stop it with Ctrl+C. Under WSL2, a server started in Linux can be opened from a browser in Windows at the same address.

To serve a different folder or use a different port:

```
./build/linux/server --root /path/to/site --port 9000
./build/linux/server --help
```

An invalid option prints the usage text and exits with code 2, and a `--root` that is not an existing folder exits with code 1, so a mistake in a service file fails at startup instead of serving 404s.

The server listens on `127.0.0.1` only, so it can be reached from this computer but not from other machines on the network.

**Deploying.** `deploy/` holds the configuration for running it on a Linux server: a `Caddyfile` for [Caddy](https://caddyserver.com/), which faces the internet, provides HTTPS with automatic certificates, and forwards requests to the server on `127.0.0.1:8080`, and a systemd unit, `mini-server.service`, which starts the server at boot, runs it as a throwaway unprivileged user, and restarts it after a crash. Both were tested end to end, including a deliberate crash.

## Design decisions

**Two layers of path traversal protection.** A request like `GET /../secret.txt` must never read a file outside `public/`.

1. Before touching the file system, any path containing `..`, a backslash, a `:` (drive letter), or `//` is rejected. Browsers remove `..` segments before sending a request, so legitimate clients never send them.
2. The resolved path is then made absolute with `std::filesystem::weakly_canonical` and compared component by component (not as a string prefix) with the root folder, so anything that slipped past the first layer still cannot escape.

Blocked paths return `404`, the same response as a file that does not exist, so the server reveals nothing about what is on disk.

**Decode once, then check.** The path is percent-decoded exactly once, after the query string is removed and before either traversal layer runs. Checking before decoding would let `%2e%2e` slip past the `..` filter, and decoding twice would turn `%252e` into `.`, a classic bypass. Encoded slashes are rejected because they would let filters and the file system disagree about where path segments begin, and encoded NUL bytes because some file APIs treat NUL as the end of a string.

**Strict parsing.** Lenient parsers that accept things like whitespace before a header colon or stray carriage returns can disagree with proxies about where a request ends, which is the basis of HTTP request smuggling. This server rejects anything ambiguous. Rejecting all duplicate headers is deliberately stricter than the specification.

**RAII for operating system resources.** `WinsockSession` starts and cleans up Winsock on Windows (Linux needs no setup, so there it does nothing), and `Socket` owns a single socket handle and closes it in its destructor. `Socket` cannot be copied, only moved, so every handle is closed exactly once, even when a function returns early.

**Testable core, thin networking layer.** All decisions live in `handleRequest`, which takes the raw request text and returns a response without touching any sockets. The networking code in `server.cpp` only accepts connections, reads, calls the handler, and sends.

**Files are described, not loaded.** A response for a file holds its path, where to start, and how many bytes to send, instead of the content itself. `BodyReader` then reads the file in 64 KB pieces and hands out the next one each time it is asked, so the event loop can wait until one piece has been sent before reading another. `HttpResponse::writeBody`, used by the thread pool, asks until the body is finished and passes each piece to a function that sends it; `toString` passes one that adds it to a string, so the tests and the fuzzer check the same reading code that serves visitors. With eight simultaneous downloads of a 63 MB video on Windows, peak memory fell from 662 MB to 8 MB. Sending this way has two consequences:

- The headers promise a `Content-Length` before the file has been read. If the file is shortened in the meantime, or cannot be read, the promise cannot be kept, so `BodyReader` reports failure and the server closes the connection. Otherwise the client would read the next response as the missing part of the file.
- Headers and body are now separate sends, and by default the system may hold back a small second send until the client confirms the first. That made small pages about 40 ms slower on Linux, so every connection sets `TCP_NODELAY`, which removed the delay.

**Return values instead of exceptions.** Expected outcomes such as a missing file or a malformed request are returned as values (`std::optional`, `HttpResponse`) rather than thrown, so every path through the code is visible. Exceptions are reserved for the truly unexpected, such as running out of memory, and they are caught around the handling of each request (in `Connection` on Linux and `handleClient` on Windows), so that one bad request cannot terminate the whole server. Without this, an exception in the event loop, or one escaping a worker thread's function, would end the entire process.

**One thread for everyone on Linux.** A thread that waits for one visitor can do nothing else, so with the thread pool, 32 visitors who loaded a page and then sat idle made the next one wait 5 seconds. On Linux the server instead asks `epoll` which sockets are ready, and only touches those. With 900 idle visitors, the next one was answered in 0.2 ms, by one thread using 5 MB of memory and no measurable processor time while everyone was idle. This only works if nothing ever waits, so the code is split into three parts:

- `Socket` can send and receive without waiting, and reports "nothing can be moved right now" as its own result, separate from a closed connection.
- `Connection` remembers how far one visitor has got: what has arrived, what is ready to send, and how much of the file is left. It contains no sockets, only bytes going in and bytes coming out, so it is tested on both platforms, even one byte at a time.
- The loop in `event_loop.cpp` moves bytes between the two. Each visitor gets one piece per turn, so a large download cannot hold up the others, and is watched for either reading or writing, never both: a socket nearly always has room to send, so watching for that with nothing to send would keep the loop spinning.

Waiting calls used to enforce the time limits, so the loop records when bytes last moved and checks once a second who has been quiet for too long. The limit of 500 visitors comes from the 1024 files a Linux process may usually have open, since each visitor can use two: the socket, and the file being sent. Without a limit, running out of them made `accept` fail while `epoll` kept reporting a waiting visitor, and the loop used a whole processor core.

**A fixed pool of worker threads on Windows.** `epoll` exists only on Linux, so Windows keeps the server's earlier design. The main thread only accepts connections and hands each one to a `ThreadPool` (`thread_pool.h`): a set of worker threads started once, a queue, one mutex guarding the queue and counters, and two condition variables, one that wakes a sleeping worker when a connection arrives and one that tells shutdown when all work is done. A worker takes the connection out of the queue while holding the lock, then serves it with the lock released, so a slow client never blocks the other workers. `submit` refuses a connection when the queue is full; the refused `Socket` is destroyed inside `submit`, which closes it, so back-pressure needs no extra code. The pool is a template, `ThreadPool<Job>`: the server uses it with `Socket`, which can only be moved, and the tests use it with plain numbers and move-only `std::unique_ptr`, so the concurrency logic is tested without any networking. With blocking sockets each worker is tied to one connection for its whole lifetime, so the pool bounds the number of threads and removes the cost of creating one per visitor, but it does not let more connections be served at once, which is what the event loop solves on Linux.

**Keep-alive only when it is safe.** One function decides whether a connection stays open, after the response is built, so every response states the decision in its `Connection` header and the server acts on that header alone. The connection is closed whenever the server cannot be sure where the next request begins: after a `400`, or when a request carries `Content-Length` or `Transfer-Encoding`. This server never reads request bodies, so an unread body would otherwise be parsed as the next request, which is how request smuggling attacks hide a second request inside the first. Bytes that arrive after the end of one request are kept (in `Connection` on Linux, in `Socket` on Windows) and used for the next. The same concern shapes `HEAD`: the response still describes the file, so `Content-Length` is correct, but an `omitBody` flag keeps the body from being read or sent, because any stray body bytes would be read by the client as the start of the next response.

**A 304 is the 200 with three changes.** A `304 Not Modified` is built from the real file response by changing its status and reason and setting `omitBody`, so it keeps the same `Content-Type`, `Last-Modified`, and `Content-Length` (the size of the cached file, as RFC 9110 requires) without any separate code path. Dates are always formatted and parsed in GMT, and parsing is strict: a date is accepted only if formatting it again reproduces the exact text, which rejects trailing junk, a wrong weekday, or impossible dates like 30 February. The dates must be equal, not merely "no newer": if a file is replaced by an older copy of itself, such as when a change is undone from a backup, its date goes backwards, and a "no newer" check would leave browsers on the undone version. An unreadable `If-Modified-Since` is ignored, so the worst case is sending the file in full.

**Ranges: never send the wrong bytes.** A `Range` header comes from the client, so `decideRange` treats it like any other untrusted input. It is a separate function with three possible answers (send part of the file, answer `416`, or ignore the header and send the whole file) and no access to files or responses, so every edge case can be tested directly. Numbers are parsed with `std::from_chars` and must use every character, so `0-1,5-9` or `5x` are ignored instead of read as a shorter range; sizes are compared before any subtraction, because `std::size_t` cannot go below zero and would wrap around to an enormous number. Whenever the header is unclear, the whole file is sent, which the standard always allows: several ranges in one request, a unit other than `bytes`, an empty file. A `416` is a fresh error page rather than the file response with its body removed, so its `Content-Length` matches what is actually sent; a mismatch there would leave the browser waiting for bytes that never come and, on a kept-alive connection, read the next response as the missing body. A cached copy that is still current wins over a range (`304` comes first), and `HEAD` ignores ranges, since the standard defines them only for `GET`. `If-Range` prevents a resumed download from joining pieces of two versions of a file: the range is honored only if the client's date matches the file's exactly, and anything else, including an `ETag` this server does not use, gets the whole file.

**Small, contained platform differences.** Windows and Linux differ in socket types, error codes, timeout formats, and date functions, but each difference is handled in one small `#ifdef _WIN32` block that turns the platform's result into a shared name or value (`SocketHandle`, `lastSocketError()`, a `converted` flag), so the logic around it is written once. The large exception is how visitors are served, described above. Two smaller differences also change behavior, not just names:

- On Linux, writing to a connection the client has already closed raises `SIGPIPE`, which terminates the process by default. Every send passes `MSG_NOSIGNAL`, so a client hanging up mid-download becomes an ordinary send error that ends only that connection.
- After a restart, Linux keeps the previous run's closed connections in `TIME-WAIT` for 60 seconds and refuses to bind the port until they expire. The server sets `SO_REUSEADDR` on Linux so it can restart immediately. It is deliberately not set on Windows, where the same option means something different: it would let another program bind the port while the server is still running.

**Security headers in one place, and only the ones that fit every site.** The headers are set in `makeResponse`, which every response is built with, including the `500` sent when a request handler fails, so no response can be sent without them. An SVG opened directly is treated by the browser as a page and would run any script inside it, so SVG files also carry `Content-Security-Policy: script-src 'none'`. Two common headers are left to the proxy in front on purpose: a full `Content-Security-Policy` for pages depends on which scripts a particular site loads, and `Strict-Transport-Security` is ignored by browsers unless it arrives over HTTPS, which Caddy provides.

**A log that visitors cannot forge.** The request line comes from whoever is connecting, so before it is logged every byte outside printable ASCII becomes `?`, it is cut to 200 characters, and `"` and `\` are escaped as `\"` and `\\`. Without this, a request containing a line break could add a fake entry to the log, and terminal escape codes could change how the log looks to whoever reads it. Each line is built in full first and then written while holding a mutex, so lines from different client threads never interleave.

**Stopping without cutting anyone off.** A signal can arrive at any instant, even in the middle of allocating memory or writing output, so the signal handler only sets an atomic flag. The main loop never waits for more than 500 ms at a time, so it notices the flag; the signal also interrupts the wait, so in practice it stops immediately. It then closes the listening socket, so new visitors are refused rather than left waiting. On Linux, visitors with nothing being sent to them are disconnected at once, and the others receive the rest of their current response. On Windows, the pool finishes the connections already accepted, including queued ones, and reports when nothing is running or waiting. Either way the wait is capped at 10 seconds, so a very slow or hostile client cannot hold the shutdown open. If the deadline passes on Windows, the server ends with `std::_Exit`, which skips destructors on purpose: the pool's destructor would `join()` the stuck worker, and `join()` has no timeout. The event loop has no such problem, because nothing in it is ever stuck.

## Tests

Eighteen test programs with 702 assertions cover request parsing, response formatting, sending files in pieces, error pages, security headers, content types, percent-decoding, keep-alive decisions, `HEAD` requests, HTTP dates and conditional requests, range requests, command-line options, file serving, including fifteen path traversal attacks, seven of them percent-encoded, non-blocking sockets, a single visitor's connection, the event loop, and the thread pool: every job runs exactly once, workers really run in parallel, a full queue refuses work, move-only jobs are never copied, and shutdown both finishes queued work promptly and gives up at its deadline. The pool tests wait for conditions instead of sleeping for fixed times, so they stay reliable on slow machines and under ThreadSanitizer. The event loop tests run the real loop in a second thread and visit it through real sockets: 100 idle visitors and a stalled download must not delay the next visitor, waiting must not use the processor, and stopping must let a download finish. Run them with `mingw32-make run` on Windows or `make run` on Linux; all of them pass on both, except that the two programs that need `epoll` are skipped on Windows.

**Fuzzing.** The tests check inputs someone thought of; a fuzzer tries the ones nobody did. Four [libFuzzer](https://llvm.org/docs/LibFuzzer.html) targets in `fuzz/` feed millions of generated inputs per minute to the code that handles untrusted text, guided by which branches each input reaches, and run under AddressSanitizer and UndefinedBehaviorSanitizer. Each one asserts properties that must hold for every input, not just that nothing crashes:

- `fuzz_date`: any date `parseHttpDate` accepts formats back to exactly the same text.
- `fuzz_decode`: `percentDecode` never makes its input longer, leaves text without `%` unchanged, and never creates a `/` or a NUL byte that was not already there.
- `fuzz_range`: for any `Range` header and any file size, `decideRange` never selects a byte outside the file, never chooses a range that ends before it starts, and ignores the header for an empty file or a unit other than `bytes`. The input is split into the header text and the file size with libFuzzer's `FuzzedDataProvider`.
- `fuzz_request`: whatever bytes arrive, `handleRequest` answers with a status the server is designed to send, always sets `Connection` to `keep-alive` or `close` (and `close` after every `400`), always includes both security headers, and never returns the contents of `test_secret.txt`, which sits outside the folder being served.

Each target starts from a few hand-written inputs in `fuzz/seeds/`. To check that the properties really catch bugs, each was run against deliberately broken copies of the code, such as one with both traversal layers removed; the fuzzer found the leak within seconds. Fuzzing needs clang and runs on Linux:

```
sudo apt install clang libclang-rt-dev   # once: the compiler and the libFuzzer runtime
make fuzz                                # build every target and run each for 60 seconds
make fuzz-request FUZZ_TIME=1800         # run one target for longer
```

Inputs that reach new code are saved in `build/fuzz/corpus-<name>/`, so each local run continues where the last one stopped.

GitHub Actions runs five jobs after each push, each on a fresh machine with a 10-minute limit so a hung test cannot block it for hours: the tests on Windows, on Ubuntu, on Ubuntu under AddressSanitizer and UndefinedBehaviorSanitizer, and on Ubuntu under ThreadSanitizer, plus every fuzz target for one minute each. A change that breaks either platform, or introduces a memory error, undefined behavior, a data race, or a fuzzer failure that a normal build would let pass silently, fails the build. If a fuzzer fails, the input that triggered it is attached to the run as a download, so it can be reproduced locally.

`test_public/` contains small files the tests serve. `test_secret.txt` sits outside that folder on purpose: it is a fake "secret" that the traversal tests try to reach, to prove they cannot. It contains no real data.

## Project structure

| File | Purpose |
|---|---|
| `http.h` / `http.cpp` | Request parsing, response building, content types, path resolution, and `handleRequest` |
| `socket.h` / `socket.cpp` | The Windows and Linux socket differences, `WinsockSession`, and the move-only `Socket` class, which buffers bytes left over from one request for the next |
| `connection.h` / `connection.cpp` | `Connection`, which tracks one visitor's requests and responses without using sockets |
| `epoll.h` / `epoll.cpp` | `Epoll`, a small class around Linux's `epoll`, which reports the sockets that are ready |
| `event_loop.h` / `event_loop.cpp` | The Linux event loop: accepting, serving, and timing out visitors, and stopping |
| `thread_pool.h` | `ThreadPool<Job>`, the fixed set of worker threads with a bounded queue and a deadline-limited shutdown |
| `options.h` / `options.cpp` | Command-line parsing (`--port`, `--root`, `--help`) and the usage text |
| `server.cpp` | `main`, which starts the event loop on Linux or the thread pool on Windows, `handleClient`, which serves one connection on a worker thread, and the access log |
| `*_test.cpp` | Test programs, found and run automatically by the Makefile |
| `test_helpers.h` | `bodyOf`, which gives the tests a response's body as it would be sent |
| `fuzz/` | The libFuzzer targets and their seed inputs |
| `.gitattributes` | Keeps Git from changing line endings in the seed files, since HTTP requires `\r\n` |
| `.github/workflows/ci.yml` | The GitHub Actions workflow that builds and tests on Windows and Linux, under three sanitizers on Linux, and runs the fuzzers |
| `deploy/` | Caddy and systemd configuration for running the server on a Linux machine |
| `public/` | The demo site the server serves |
| `test_public/`, `test_secret.txt` | Fixtures for the file-serving and traversal tests |

## Limitations

This is a learning project, not a production server.

- On Windows, each worker serves one connection at a time, and an idle keep-alive connection keeps its worker busy until it times out after 5 seconds. Browsers open up to six connections per site, so with 32 workers about 5 visitors are served at the same moment, with more waiting briefly in the queue. The Linux event loop does not have this limit.
- On Linux, sockets never make the loop wait, but reading a file can: a slow disk would hold up every visitor for as long as one 64 KB read takes. The loop also runs on a single processor core.
- Only `GET` and `HEAD` are supported; other methods get `405 Method Not Allowed`.
- A request for several ranges at once gets the whole file instead of a `multipart/byteranges` response. Browsers playing video ask for one range at a time, so this rarely matters.
- Caching uses dates only: there are no `ETag` validators, and `If-Modified-Since` is accepted only in the standard date format, not the two obsolete formats RFC 9110 also allows.
- It has been tested on Windows and on Linux (Ubuntu), but not on macOS.

## About this project

I built this project step by step to learn networking and C++, using Claude as a tutor and code reviewer. The design decisions and implementation are my own.
