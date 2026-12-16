/**
 * @file digest.mm
 * @brief Uses the Apple system digest without initializing an external provider.
 */

#include "../../hardware-code.h"

#import <CommonCrypto/CommonDigest.h>

namespace XOS::HardwareCode {

/**
 * @brief Computes SHA-256 directly into caller storage.
 * @param input Borrowed message within the system one-shot length limit.
 * @param output Writable 32-byte destination.
 * @return True only when the complete digest is available.
 */
bool ComputeSha256(std::span<const std::uint8_t> input, Code& output) noexcept {
    /*
     * Do not truncate a caller-supplied length when converting to CC_LONG.
     */
    if (std::uint64_t{input.size()} > UINT32_MAX) {
        return false;
    }
    return CC_SHA256(input.data(), static_cast<CC_LONG>(input.size()), output.data()) != nullptr;
}
}
