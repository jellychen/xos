/**
 * @file wire.h
 * @brief Reads and writes SSH and SFTP network-order primitives.
 */

#ifndef XOS_SERVICE_PROTOCOL_SSH_WIRE_H
#define XOS_SERVICE_PROTOCOL_SSH_WIRE_H

#include <cstdint>
#include <string>
#include <string_view>

namespace XOS::Service::Detail {

/**
 * @brief Read and consume a 32-bit integer.
 * @param bytes Borrowed remaining input.
 * @param value Output number.
 * @return True if four bytes were consumed.
 */
inline bool ReadSsh32(std::string_view& bytes, std::uint32_t& value) {
    if (bytes.size() < 4) {
        return false;
    }
    value = 0;
    for (unsigned index = 0; index < 4; ++index) {
        value = (value << 8U) | static_cast<unsigned char>(bytes[index]);
    }
    bytes.remove_prefix(4);
    return true;
}

/**
 * @brief Read and consume an SSH string.
 * @param bytes Borrowed remaining input.
 * @param value Borrowed field bytes.
 * @return True if the complete field fits.
 */
inline bool ReadSshString(std::string_view& bytes, std::string_view& value) {
    std::uint32_t size = 0;
    if (!ReadSsh32(bytes, size) || size > bytes.size()) {
        return false;
    }
    value = bytes.substr(0, size);
    bytes.remove_prefix(size);
    return true;
}

/**
 * @brief Append a network-order integer.
 * @param bytes Destination bytes.
 * @param value Number to write.
 */
inline void PutSsh32(std::string& bytes, std::uint32_t value) {
    for (unsigned index = 0; index < 4; ++index) {
        bytes.push_back(static_cast<char>(value >> (24U - index * 8U)));
    }
}

/**
 * @brief Append an SSH length-prefixed string.
 * @param bytes Destination bytes.
 * @param value Borrowed field bytes.
 */
inline void PutSshString(std::string& bytes, std::string_view value) {
    PutSsh32(bytes, static_cast<std::uint32_t>(value.size()));
    bytes.append(value);
}

/**
 * @brief Append a positive, minimally encoded SSH mpint.
 * @param bytes Destination bytes.
 * @param value Borrowed positive integer in network byte order.
 */
inline void PutSshInteger(std::string& bytes, std::string_view value) {
    const auto first = value.find_first_not_of('\0');
    if (first == value.npos) {
        PutSsh32(bytes, 0);
        return;
    }
    value.remove_prefix(first);
    const bool pad = (static_cast<unsigned char>(value.front()) & 128U) != 0;
    PutSsh32(bytes, static_cast<std::uint32_t>(value.size() + pad));
    if (pad) {
        bytes.push_back('\0');
    }
    bytes.append(value);
}

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_PROTOCOL_SSH_WIRE_H
