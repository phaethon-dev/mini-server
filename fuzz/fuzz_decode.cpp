#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <cassert>
#include <cstddef>
#include "../http.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    const std::string text(reinterpret_cast<const char *>(data), size);
    const std::optional<std::string> decoded = percentDecode(text);

    // property 4: no '%' -> must succeed and be unchanged
    if (text.find('%') == std::string::npos)
    {
        assert(decoded);
        assert(*decoded == text);
    }
    if (decoded)
    {
        assert(decoded->size() <= text.size()); // property 1: decoded string is never longer than the original
        const auto countSlashes = std::count(text.begin(), text.end(), '/');
        const auto countDecodedSlashes = std::count(decoded->begin(), decoded->end(), '/');
        assert(countDecodedSlashes == countSlashes); // property 2: decoded slashes == original slashes
        const auto countNul = std::count(text.begin(), text.end(), '\0');
        const auto countDecodedNul = std::count(decoded->begin(), decoded->end(), '\0');
        assert(countDecodedNul == countNul); // property 3: decoded null bytes == original null bytes
    }
    return 0;
}
