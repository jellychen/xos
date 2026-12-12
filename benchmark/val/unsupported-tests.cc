/**
 * @file unsupported-tests.cc
 * @brief Checks the public Val API when wire transfer is unavailable.
 */

#include "components/val/codec.h"

#include <array>
#include <cstdio>
#include <utility>
#include <vector>

/**
 * @brief Verify that unsupported operations leave both borrowed and owned buffers intact.
 * @return Zero when the query and all codec entry points agree.
 */
int main() {
    using namespace XOS::Val;

    static_assert(noexcept(IsCurrentSystemSupported()));
    if (IsCurrentSystemSupported() != XOS::SystemSupport::UNSUPPORTED) {
        return 1;
    }

    /* A valid V1 buffer frame would normally transfer the vector allocation to Val. */
    std::vector<std::uint8_t>    input{0x56, 0x41, 0x4c, 1, 7, 9, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    const auto                   original = input;
    const auto*                  address  = input.data();
    const auto                   value    = Value::Buffer(std::span(input).subspan(6));
    std::array<std::uint8_t, 32> output{};
    output.fill(0xa5);
    const auto untouched = output;
    CodecError error{};

    if (SerializedSize(value) || SerializeBufferParts(value) || DeserializeBufferView(input)) {
        return 2;
    }
    if (Serialize(value, &error) || error != CodecError::UNSUPPORTED) {
        return 3;
    }
    error = CodecError::NONE;
    if (SerializeInto(value, output, &error) || error != CodecError::UNSUPPORTED ||
        output != untouched) {
        return 4;
    }
    error = CodecError::NONE;
    if (Deserialize(input, &error) || error != CodecError::UNSUPPORTED) {
        return 5;
    }
    error = CodecError::NONE;
    if (DeserializeOwned(std::move(input), &error) || error != CodecError::UNSUPPORTED ||
        input.data() != address || input != original) {
        return 6;
    }
    std::puts("val unsupported tests passed");
    return 0;
}
