/**
 * @file value.h
 * @brief Encodes typed settings as single MMKV byte records.
 */

#ifndef XOS_COMPONENTS_MMKV_VALUE_H
#define XOS_COMPONENTS_MMKV_VALUE_H

#include <algorithm>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace XOS::MMKV::Detail {

/**
 * @brief Scalar types with a fixed-width representation in the settings format.
 */
template <typename T>
concept Scalar = std::same_as<T, std::remove_cv_t<T>> &&
                 ((std::integral<T> && sizeof(T) <= 8) || std::same_as<T, float> ||
                  std::same_as<T, double> || std::same_as<T, std::byte>);

/**
 * @brief Types that can own a decoded sequence element.
 */
template <typename T>
concept Element = Scalar<T> || std::same_as<T, std::string>;

/**
 * @brief Owned results supported by Get, including byte buffers and packed booleans.
 */
template <typename T>
concept Value =
    Element<T> || (requires {
        typename T::value_type;
    } && std::same_as<T, std::vector<typename T::value_type>> && Element<typename T::value_type>);

/**
 * @brief Select a stable scalar tag independent of compiler names and host integer aliases.
 * @return One byte identifying the scalar kind, signedness and storage width.
 */
template <Element T>
constexpr char Tag() noexcept {
    if constexpr (std::same_as<T, std::string>) {
        return 's';
    } else if constexpr (std::same_as<T, bool>) {
        return 'b';
    } else if constexpr (std::same_as<T, float>) {
        return 'f';
    } else if constexpr (std::same_as<T, double>) {
        return 'd';
    } else {
        /*
         * Unsigned octets and std::byte are interchangeable binary data.
         */
        return static_cast<char>((std::is_signed_v<T> ? 0x10 : 0x20) + sizeof(T));
    }
}

/**
 * @brief Start a versioned record with a scalar or vector element type.
 * @param tag Stable element identifier.
 * @param sequence True for a sequence, including an empty one.
 * @return Owned header ready for its payload.
 */
[[nodiscard]] inline std::string Header(char tag, bool sequence) {
    return {'X', '1', sequence ? 'v' : 's', tag};
}

/**
 * @brief Convert fixed-width elements between little-endian storage and native order.
 * @param bytes Writable object representations, aligned or unaligned.
 * @param width Size of each element in bytes.
 * @pre The payload size is an exact multiple of width.
 */
inline void ConvertOrder(std::span<char> bytes, std::size_t width) noexcept {
    if constexpr (std::endian::native == std::endian::big) {
        /*
         * Only reverse within one element. Array order is independent of byte order.
         */
        while (!bytes.empty()) {
            std::reverse(bytes.begin(), bytes.begin() + width);
            bytes = bytes.subspan(width);
        }
    }
}

/**
 * @brief Append a scalar or contiguous numeric range to a record.
 * @param record Destination containing the header and any preceding fields.
 * @param values Input borrowed for this call.
 * @throws std::length_error If the record exceeds the string size limit.
 */
template <Scalar T>
void Append(std::string& record, std::span<const T> values) {
    if constexpr (std::same_as<T, bool>) {
        /*
         * Persist canonical boolean bytes independent of the compiler representation.
         */
        for (bool value : values) {
            record.push_back(value ? 1 : 0);
        }
    } else if (!values.empty()) {
        /*
         * Copy the entire range once on little-endian targets.
         */
        const auto start = record.size();
        record.append(reinterpret_cast<const char*>(values.data()), values.size_bytes());
        ConvertOrder(std::span(record).subspan(start), sizeof(T));
    }
}

/**
 * @brief Encode a sequence of strings with independent byte lengths.
 * @param record Destination with a string vector header.
 * @param values Strings borrowed for this call.
 * @throws std::length_error If a field exceeds the format limit.
 */
void Append(std::string& record, std::span<const std::string> values);

/**
 * @brief Read length-prefixed strings until the record boundary.
 * @param bytes Borrowed payload after the type header.
 * @return Owned strings in their original order.
 * @throws std::runtime_error If any length or string is truncated.
 */
[[nodiscard]] std::vector<std::string> ReadStrings(std::string_view bytes);

/**
 * @brief Decode a scalar or sequence into storage owned by the caller.
 * @param record Complete MMKV payload, owned by the current read.
 * @return The requested type, or no value when the stored type differs.
 * @throws std::runtime_error If the payload has an invalid size or representation.
 */
template <Value T>
[[nodiscard]] std::optional<T> Decode(std::string& record) {
    /*
     * Check the header before using disk bytes as a count or an object representation.
     */
    constexpr bool kSequence = !Element<T>;
    using Item        = typename std::conditional_t<kSequence, T, std::vector<T>>::value_type;
    const auto header = Header(Tag<Item>(), kSequence);
    if (record.size() < header.size() || !record.starts_with("X1")) {
        throw std::runtime_error("Invalid MMKV record header");
    }
    if (!record.starts_with(header)) {
        return std::nullopt;
    }
    auto bytes = std::span(record).subspan(header.size());
    if constexpr (std::same_as<T, std::string>) {
        record.erase(0, header.size());
        return std::move(record);
    } else if constexpr (std::same_as<Item, std::string>) {
        return ReadStrings({bytes.data(), bytes.size()});
    } else if constexpr (std::same_as<Item, bool>) {
        /*
         * Reject invalid bit patterns before constructing native boolean values.
         */
        if ((!kSequence && bytes.size() != 1) ||
            std::any_of(
                bytes.begin(), bytes.end(), [](char byte) { return byte != 0 && byte != 1; })) {
            throw std::runtime_error("Invalid MMKV boolean payload");
        }
        if constexpr (kSequence) {
            return T(bytes.begin(), bytes.end());
        } else {
            return bytes.front() != 0;
        }
    } else {
        /*
         * Never cast an unaligned string buffer to a pointer to the destination type.
         */
        if (bytes.size() % sizeof(Item) != 0 || (!kSequence && bytes.size() != sizeof(Item))) {
            throw std::runtime_error("Invalid MMKV numeric payload");
        }
        ConvertOrder(bytes, sizeof(Item));
        if constexpr (kSequence) {
            T result(bytes.size() / sizeof(Item));
            if (!bytes.empty()) {
                std::memcpy(result.data(), bytes.data(), bytes.size());
            }
            return result;
        } else {
            T result;
            std::memcpy(&result, bytes.data(), sizeof(T));
            return result;
        }
    }
}

/**
 * @brief Commit one complete typed record to the shared store.
 * @param key Nonempty key borrowed for this call.
 * @param record Header and payload borrowed until the native write completes.
 * @throws std::invalid_argument If the key is empty.
 * @throws std::runtime_error If opening the store or writing fails.
 */
void Write(std::string_view key, std::string_view record);

/**
 * @brief Read one complete typed record without exposing a memory-mapped pointer.
 * @param key Nonempty key borrowed for this call.
 * @return Owned record bytes or no value for an absent key.
 * @throws std::invalid_argument If the key is empty.
 * @throws std::runtime_error If opening the store or reading fails.
 */
[[nodiscard]] std::optional<std::string> Read(std::string_view key);

}  // namespace XOS::MMKV::Detail

#endif
