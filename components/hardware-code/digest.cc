/**
 * @file digest.cc
 * @brief Adapts the native Crypto provider to the portable request builder.
 */

#include "hardware-code.h"

#include "../crypto/hash.h"

namespace XOS::HardwareCode {

/**
 * @brief Converts provider exceptions into a failed request.
 * @param input Borrowed framed message.
 * @param output Caller-owned digest destination.
 * @return True only after writing the entire digest.
 */
bool ComputeSha256(std::span<const std::uint8_t> input, Code& output) noexcept {
    try {
        /*
         * Independent contexts avoid shared mutable state and locking.
         */
        thread_local Crypto::Hash digest("SHA256");
        return digest.ResetAndDigestInto(input, output) == output.size();
    } catch (...) {
        return false;
    }
}
}
