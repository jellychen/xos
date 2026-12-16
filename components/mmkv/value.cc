/**
 * @file value.cc
 * @brief Handles variable-length elements in typed MMKV records.
 */

#include "value.h"

#include <limits>

namespace XOS::MMKV::Detail {

/**
 * @brief Write a little-endian length followed by each string's exact bytes.
 * @param record Destination with a string vector header.
 * @param values Strings borrowed for this call.
 * @throws std::length_error If a string cannot fit a 32-bit length field.
 */
void Append(std::string& record, std::span<const std::string> values) {
    /*
     * Separate lengths preserve empty strings, embedded nulls and repeated values.
     */
    for (const auto& value : values) {
        if (value.size() > std::numeric_limits<std::uint32_t>::max()) {
            throw std::length_error("MMKV string exceeds the 32-bit field limit");
        }
        const auto size = static_cast<std::uint32_t>(value.size());
        Append(record, std::span(&size, 1));
        record.append(value);
    }
}

/**
 * @brief Decode bounded string fields without trusting a persisted element count.
 * @param bytes Payload borrowed until decoding completes.
 * @return Owned strings in storage order.
 * @throws std::runtime_error If a field crosses the end of the record.
 */
std::vector<std::string> ReadStrings(std::string_view bytes) {
    /*
     * Each iteration consumes at least the length field, even for an empty string.
     */
    std::vector<std::string> result;
    while (!bytes.empty()) {
        std::uint32_t size;
        if (bytes.size() < sizeof(size)) {
            throw std::runtime_error("Truncated MMKV string length");
        }
        std::memcpy(&size, bytes.data(), sizeof(size));
        ConvertOrder({reinterpret_cast<char*>(&size), sizeof(size)}, sizeof(size));
        bytes.remove_prefix(sizeof(size));
        if (size > bytes.size()) {
            throw std::runtime_error("Truncated MMKV string payload");
        }
        result.emplace_back(bytes.substr(0, size));
        bytes.remove_prefix(size);
    }
    return result;
}

}  // namespace XOS::MMKV::Detail
