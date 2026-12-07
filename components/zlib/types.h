/**
 * @file types.h
 * @brief Declares byte buffers used by the compression interfaces.
 */

#ifndef NXR_COMPONENTS_ZLIB_TYPES_H
#define NXR_COMPONENTS_ZLIB_TYPES_H

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace XOS::Zlib {

/**
 * @brief Owns binary input or output bytes.
 */
using Buffer = std::vector<std::uint8_t>;

/**
 * @brief Borrows contiguous input bytes.
 */
using Bytes = std::span<const std::uint8_t>;

/**
 * @brief View an existing UTF-8 string as codec input.
 * @param input Text whose storage must outlive the returned view.
 * @return The original string bytes, including embedded null bytes.
 */
[[nodiscard]] inline Bytes AsBytes(std::string_view input) noexcept {
    return {reinterpret_cast<const std::uint8_t*>(input.data()), input.size()};
}

}  // namespace XOS::Zlib

#endif
