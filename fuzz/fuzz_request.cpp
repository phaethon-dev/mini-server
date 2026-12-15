#include <cassert>
#include <cstddef>
#include <cstdint>
#include <string>
#include "../http.h"

const std::string SECRET = "TOP-SECRET-DO-NOT-SERVE";

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    // 1. turn the fuzzer's bytes into a std::string
    const std::string text(reinterpret_cast<const char *>(data), size);
    // 2. call handleRequest on it
    const HttpResponse response = handleRequest(text, "test_public");
    // 3. assert that the response has a valid status code
    static const int validStatusCodes[] = {200, 206, 304, 400, 404, 405, 416};
    bool isValidStatusCode = false;
    for (int code : validStatusCodes)
    {
        if (response.status == code)
        {
            isValidStatusCode = true;
            break;
        }
    }
    assert(isValidStatusCode); // property 1: response status code must be one of the valid codes
    const std::string responseString = response.toString();
    assert(responseString.find(SECRET) == std::string::npos); // property 2: response must not contain the secret string
    const std::string connectionHeader = response.headers.count("Connection") ? response.headers.at("Connection") : "";
    assert(connectionHeader == "keep-alive" || connectionHeader == "close"); // property 3: Connection header must be either "keep-alive" or "close"
    if (response.status == 400)
    {
        assert(connectionHeader == "close"); // property 4: if status is 400, the connection must be closed
    }
    const std::string xContentTypeOptionsHeader = response.headers.count("X-Content-Type-Options") ? response.headers.at("X-Content-Type-Options") : "";
    assert(xContentTypeOptionsHeader == "nosniff"); // property 5: X-Content-Type-Options header must be "nosniff"
    const std::string xFrameOptionsHeader = response.headers.count("X-Frame-Options") ? response.headers.at("X-Frame-Options") : "";
    assert(xFrameOptionsHeader == "DENY"); // property 6: X-Frame-Options header must be "DENY"
    return 0;
}
