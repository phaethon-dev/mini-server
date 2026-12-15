// Built in WSL with clang only (make fuzz); Windows has no libFuzzer
#include <cstddef>
#include <cstdint>
#include <string>
#include <cassert>
#include <fuzzer/FuzzedDataProvider.h>
#include "../http.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t *data, std::size_t size)
{
    FuzzedDataProvider input(data, size);
    const std::size_t fileSize = input.ConsumeIntegral<std::size_t>();
    const std::string value = input.ConsumeRemainingBytesAsString();
    const RangeDecision decision = decideRange(value, fileSize);
    if (decision.result == RangeResult::Partial)
    {
        assert(decision.first <= decision.last);
        assert(decision.last < fileSize);
    }
    if (fileSize == 0)
    {
        assert(decision.result == RangeResult::Ignore);
    }
    if (value.substr(0, 6) != "bytes=")
    {
        assert(decision.result == RangeResult::Ignore);
    }
    return 0;
}
