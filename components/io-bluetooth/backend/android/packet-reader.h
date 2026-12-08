/**
 * @file packet-reader.h
 * @brief Decodes the bounded response framing used by the Android Bluetooth host.
 */

#ifndef XOS_IO_BLUETOOTH_BACKEND_ANDROID_PACKET_READER_H
#define XOS_IO_BLUETOOTH_BACKEND_ANDROID_PACKET_READER_H

#include "../../notification.h"

#include <bit>
#include <span>
#include <stdexcept>

namespace XOS::Bluetooth::Detail {

/**
 * @brief Reads typed values from a length-prefixed binary Android reply.
 */
class PacketReader {
public:

    /**
     * @brief Borrows a valid reply body for the duration of parsing.
     * @param bytes Borrowed payload.
     */
    explicit PacketReader(std::span<const std::uint8_t> bytes) : remaining_(bytes) {
    }

    /**
     * @brief Reads a single byte.
     * @return Byte value.
     * @throws std::out_of_range If the reply ends before this value.
     */
    std::uint8_t Byte() {
        return Consume(1).front();
    }

    /**
     * @brief Reads a big-endian signed integer.
     * @return Decoded Java int value.
     * @throws std::out_of_range If the reply ends before this value.
     */
    std::int32_t Integer() {
        std::uint32_t value = 0;
        for (const auto byte : Consume(4)) {
            value = (value << 8) | byte;
        }
        return std::bit_cast<std::int32_t>(value);
    }

    /**
     * @brief Reads a size and checks it fits within the remainder of the packet.
     * @return Nonnegative number of bytes or records to read.
     * @throws std::out_of_range If the size is inconsistent with the response.
     */
    std::size_t Count() {
        const auto count = Integer();
        if (count < 0 || static_cast<std::size_t>(count) > remaining_.size()) {
            throw std::out_of_range("invalid Android Bluetooth reply length");
        }
        return static_cast<std::size_t>(count);
    }

    /**
     * @brief Reads a length-prefixed UTF-8 string.
     * @return Owned text.
     * @throws std::out_of_range If the size is inconsistent with the response.
     */
    std::string Text() {
        const auto bytes = Consume(Count());
        return {bytes.begin(), bytes.end()};
    }

    /**
     * @brief Reads a length-prefixed byte sequence.
     * @return Owned byte vector.
     * @throws std::out_of_range If the size is inconsistent with the response.
     */
    Bytes Value() {
        const auto bytes = Consume(Count());
        return {bytes.begin(), bytes.end()};
    }

private:

    /**
     * @brief Takes a verified prefix of the remaining reply.
     * @param size Number of bytes requested.
     * @return Prefix with the same lifetime as the packet buffer.
     * @throws std::out_of_range If the packet is truncated.
     */
    std::span<const std::uint8_t> Consume(std::size_t size) {
        if (size > remaining_.size()) {
            throw std::out_of_range("truncated Android Bluetooth reply");
        }
        const auto bytes = remaining_.first(size);
        remaining_       = remaining_.subspan(size);
        return bytes;
    }

    /**
     * @brief Unconsumed borrowed response bytes.
     */
    std::span<const std::uint8_t> remaining_;
};

}  // namespace XOS::Bluetooth::Detail

#endif  // XOS_IO_BLUETOOTH_BACKEND_ANDROID_PACKET_READER_H
