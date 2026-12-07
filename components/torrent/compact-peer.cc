/**
 * @file compact-peer.cc
 * @brief Converts compact peer bytes to a portable numeric socket address.
 */

#include "compact-peer.h"

#include <charconv>
#include <stdexcept>

namespace XOS::Torrent::Detail {

/**
 * @brief Converts one compact IPv4 or IPv6 peer.
 * @param bytes Binary endpoint in network order.
 * @return Decoded numeric address and port.
 */
Peer DecodePeer(std::string_view bytes) {
    if (bytes.size() != 6 && bytes.size() != 18) {
        throw std::invalid_argument("Invalid compact peer length");
    }
    const auto size = bytes.size() - 2;
    Peer       peer;
    if (size == 4) {
        for (std::size_t index = 0; index < size; ++index) {
            if (index != 0) {
                peer.address_ += '.';
            }
            peer.address_ += std::to_string(static_cast<unsigned char>(bytes[index]));
        }
    } else {
        for (std::size_t index = 0; index < size; index += 2) {
            char       word[4];
            const auto value = static_cast<unsigned char>(bytes[index]) * 256 +
                               static_cast<unsigned char>(bytes[index + 1]);
            const auto token = std::to_chars(word, word + sizeof(word), value, 16);
            if (index != 0) {
                peer.address_ += ':';
            }
            peer.address_.append(word, token.ptr);
        }
    }
    peer.port_ = static_cast<std::uint16_t>(
        static_cast<unsigned char>(bytes[size]) * 256 +
        static_cast<unsigned char>(bytes[size + 1]));
    return peer;
}

}
