#include <cassert>
#include <cstddef>
#include <cstdint>
#include <string>
#include "../http.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    // 1. turn the fuzzer's bytes into a std::string
    const std::string text(reinterpret_cast<const char *>(data), size);
    // 2. call parseHttpDate on it
    auto date = parseHttpDate(text);
    // 3. if it returned a date, assert that formatHttpDate(date) == the original text
    if (date)
    {
        assert(formatHttpDate(*date) == text);
    }
    return 0;
}
