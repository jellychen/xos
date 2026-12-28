/**
 * @file decimal.h
 * @brief Freestanding decimal conversion shared by command and stream output.
 */

#ifndef MINIOS_USER_DECIMAL_H
#define MINIOS_USER_DECIMAL_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Divides by ten without a 64-bit division runtime on narrow machines.
 * @param value Unsigned input, replaced by its quotient.
 * @return Least significant decimal digit of the input.
 */
[[nodiscard]] inline unsigned PopDigit(uint64_t& value) noexcept {
    if constexpr (sizeof(uintptr_t) == sizeof(uint64_t)) {
        const auto digit = static_cast<unsigned>(value % 10);
        value /= 10;
        return digit;
    }

    /*
     * Append the lower half in two steps. Each carry fits in four bits,
     * so neither partial dividend needs a wide divide.
     */
    const uint32_t high   = value >> 32;
    const uint32_t low    = static_cast<uint32_t>(value);
    const uint32_t carry  = high % 10;
    const uint32_t middle = (carry << 16) | (low >> 16);
    const uint32_t last   = (middle % 10 << 16) | (low & 65535);
    value = (static_cast<uint64_t>(high / 10) << 32) | (middle / 10 << 16) | (last / 10);
    return last % 10;
}

}  // namespace XOS::MiniOS::Detail

#endif
