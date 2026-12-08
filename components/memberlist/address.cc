/**
 * @file address.cc
 * @brief Parses and formats numeric IPv4 and IPv6 addresses without a platform SDK.
 */

#include "address.h"

#include <algorithm>
#include <charconv>
#include <span>

namespace XOS::Memberlist {

namespace {

/**
 * @brief Parses exactly four decimal octets.
 * @param text Dotted IPv4 literal.
 * @param bytes Target octets.
 * @return True for a complete IPv4 address.
 */
bool ParseV4(std::string_view text, std::span<std::uint8_t, 4> bytes) {
    // The final octet must consume the remainder of the literal.
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        const auto end  = text.find('.');
        const auto part = text.substr(0, end);
        if (part.empty()) {
            return false;
        }
        unsigned   value  = 0;
        const auto result = std::from_chars(part.data(), part.data() + part.size(), value);
        if (result.ec != std::errc{} || result.ptr != part.data() + part.size() || value > 255 ||
            ((index == 3) != (end == std::string_view::npos))) {
            return false;
        }
        bytes[index] = static_cast<std::uint8_t>(value);
        if (index != 3) {
            text.remove_prefix(end + 1);
        }
    }
    return true;
}

/**
 * @brief Parses a sequence of IPv6 words on one side of a compressed run.
 * @param text Hexadecimal words and optional final IPv4 literal.
 * @param words Target for parsed words in host byte order.
 * @param count Output word count.
 * @param allowV4 Whether this side may end in an IPv4 literal.
 * @return True if all words fit and parse.
 */
bool ParseWords(
    std::string_view         text,
    std::span<std::uint16_t> words,
    std::size_t&             count,
    bool                     allowV4) {
    // An empty side of a compressed run occupies no explicit words.
    while (!text.empty()) {
        const auto end  = text.find(':');
        const auto part = text.substr(0, end);
        if (count == words.size() || part.empty()) {
            return false;
        }
        if (part.find('.') != std::string_view::npos) {
            std::array<std::uint8_t, 4> tail{};
            if (!allowV4 || end != std::string_view::npos || words.size() - count < 2 ||
                !ParseV4(part, tail)) {
                return false;
            }
            words[count++] = static_cast<std::uint16_t>((tail[0] << 8) | tail[1]);
            words[count++] = static_cast<std::uint16_t>((tail[2] << 8) | tail[3]);
            return true;
        }
        const auto result =
            std::from_chars(part.data(), part.data() + part.size(), words[count], 16);
        if (part.size() > 4 || result.ec != std::errc{} ||
            result.ptr != part.data() + part.size()) {
            return false;
        }
        ++count;
        if (end == std::string_view::npos) {
            return true;
        }
        text.remove_prefix(end + 1);
        if (text.empty()) {
            return false;
        }
    }
    return true;
}

}

/**
 * @brief Decodes an IP literal into portable network-order storage.
 * @param ip Literal without scope, brackets, or port.
 * @param port Host-order port.
 * @return V4 or V6 endpoint, or an invalid address.
 */
Address Address::Parse(std::string_view ip, std::uint16_t port) {
    // Separate the compressed region before reading explicit words.
    Address address;
    address.port_ = port;
    if (ip.find(':') == std::string_view::npos) {
        if (ParseV4(ip, std::span(address.ip_).first<4>())) {
            address.size_ = 4;
        }
        return address;
    }

    std::array<std::uint16_t, 8> words{};
    std::array<std::uint16_t, 8> tail{};
    std::size_t                  left  = 0;
    std::size_t                  right = 0;
    const auto                   gap   = ip.find("::");
    if (gap == std::string_view::npos) {
        if (!ParseWords(ip, words, left, true) || left != words.size()) {
            return address;
        }
    } else {
        if (!ParseWords(ip.substr(0, gap), words, left, false) ||
            !ParseWords(ip.substr(gap + 2), tail, right, true) || left + right >= words.size()) {
            return address;
        }
        std::copy_n(tail.begin(), right, words.end() - right);
    }

    // Normalize IPv4-mapped IPv6 to the same address used by a native IPv4 socket.
    if (std::all_of(words.begin(), words.begin() + 5, [](auto word) { return word == 0; }) &&
        words[5] == 0xffff) {
        address.size_ = 4;
        for (std::size_t index = 0; index < 2; ++index) {
            address.ip_[index * 2]     = static_cast<std::uint8_t>(words[6 + index] >> 8);
            address.ip_[index * 2 + 1] = static_cast<std::uint8_t>(words[6 + index]);
        }
        return address;
    }
    address.size_ = 16;
    for (std::size_t index = 0; index < words.size(); ++index) {
        address.ip_[index * 2]     = static_cast<std::uint8_t>(words[index] >> 8);
        address.ip_[index * 2 + 1] = static_cast<std::uint8_t>(words[index]);
    }
    return address;
}

/**
 * @brief Formats the endpoint without requiring a native socket library.
 * @return Numeric IP and decimal port.
 */
std::string Address::ToString() const {
    // Expanded IPv6 avoids ambiguity while keeping conversion independent of the system.
    std::string text;
    if (size_ == 4) {
        for (std::size_t index = 0; index < 4; ++index) {
            if (index != 0) {
                text.push_back('.');
            }
            text += std::to_string(ip_[index]);
        }
    } else if (size_ == 16) {
        text.push_back('[');
        for (std::size_t index = 0; index < 16; index += 2) {
            if (index != 0) {
                text.push_back(':');
            }
            char       buffer[4];
            const auto result = std::to_chars(
                buffer, buffer + sizeof(buffer), (ip_[index] << 8) | ip_[index + 1], 16);
            text.append(buffer, result.ptr);
        }
        text.push_back(']');
    }
    text.push_back(':');
    text += std::to_string(port_);
    return text;
}

}
