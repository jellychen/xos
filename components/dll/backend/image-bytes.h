/**
 * @file image-bytes.h
 * @brief Reads fixed-size metadata and strings from bounded native image bytes.
 */

#ifndef XOS_DLL_BACKEND_IMAGE_BYTES_H
#define XOS_DLL_BACKEND_IMAGE_BYTES_H

#include <cstddef>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>

namespace XOS::Dll::Detail {

/**
 * @brief Read-only view of a checked native image region.
 */
using Bytes = std::span<const std::byte>;

/**
 * @brief Copy a native-format value without requiring alignment or a materialized object.
 * @tparam T Trivially copyable representation read from the image.
 * @param bytes Bounded readable storage.
 * @param offset Byte index relative to the start of the storage.
 * @return Copied value, or empty when the region is too short.
 */
template <class T>
std::optional<T> Read(Bytes bytes, std::size_t offset = 0) noexcept {
    if (offset > bytes.size() || sizeof(T) > bytes.size() - offset) {
        return std::nullopt;
    }
    T value{};
    std::memcpy(&value, bytes.data() + offset, sizeof(T));
    return value;
}

/**
 * @brief Find a string terminated within its containing table.
 * @param bytes Bounded readable storage.
 * @param offset Byte index of the first character.
 * @return Borrowed name, or empty when no complete string is present.
 */
inline std::optional<std::string_view> ReadString(Bytes bytes, std::size_t offset) noexcept {
    if (offset >= bytes.size()) {
        return std::nullopt;
    }
    const auto* start = reinterpret_cast<const char*>(bytes.data() + offset);
    const auto* end   = static_cast<const char*>(std::memchr(start, 0, bytes.size() - offset));
    if (!end) {
        return std::nullopt;
    }
    return std::string_view(start, static_cast<std::size_t>(end - start));
}

}  // namespace XOS::Dll::Detail

#endif  // XOS_DLL_BACKEND_IMAGE_BYTES_H
