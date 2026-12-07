/**
 * @file bytes.h
 * @brief Binary values shared by the native crypto interfaces.
 */

#ifndef XOS_CRYPTO_BYTES_H
#define XOS_CRYPTO_BYTES_H

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace XOS::Crypto {

/**
 * @brief An owned sequence of bytes. Callers control its lifetime.
 */
using Bytes = std::vector<std::uint8_t>;

/**
 * @brief Borrowed input bytes, valid for the duration of a synchronous call.
 */
using ByteView = std::span<const std::uint8_t>;

/**
 * @brief Borrows the UTF-8 bytes of a string without copying or decoding.
 * @param text Storage that must outlive the returned span.
 * @return A read-only view over the complete string, including embedded NULs.
 */
[[nodiscard]] inline ByteView AsBytes(std::string_view text) noexcept {
    return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

}  // namespace XOS::Crypto

#endif
