/**
 * @file bytes.h
 * @brief Bounds-checked big-endian reads for portable font tables.
 */

#ifndef XOS_PICASSO_FONT_BYTES_H
#define XOS_PICASSO_FONT_BYTES_H

#include <bit>
#include "../core/failure.h"
#include <cstdint>
#include <span>
#include <stdexcept>

namespace XOS::Picasso::Detail {

/**
 * @brief Borrows bytes, reporting invalid offsets before reading font data.
 */
class Bytes {
public:

    /**
     * @brief Borrows an immutable byte buffer.
     * @param data Storage that outlives this view.
     */
    explicit Bytes(std::span<const std::uint8_t> data) noexcept : data_(data) {
    }

    /**
     * @brief Reads the byte length.
     * @return Buffer length in bytes.
     */
    [[nodiscard]] std::size_t Size() const noexcept {
        return data_.size();
    }

    /**
     * @brief Borrows a checked subrange.
     * @param offset Offset from the start, in bytes.
     * @param count Length in bytes.
     * @return Borrowed slice.
     * @throws std::invalid_argument If the subrange escapes this view.
     */
    [[nodiscard]] Bytes Slice(std::size_t offset, std::size_t count) const {
        if (offset > data_.size() || count > data_.size() - offset) {
            Detail::Fail<std::invalid_argument>("Picasso font data is truncated");
        }
        return Bytes(data_.subspan(offset, count));
    }

    /**
     * @brief Reads an unsigned byte.
     * @param offset Byte position.
     * @return Value at the given offset.
     */
    [[nodiscard]] std::uint8_t U8(std::size_t offset) const {
        return Slice(offset, 1).data_[0];
    }

    /**
     * @brief Reads an unsigned big-endian 16-bit value.
     * @param offset Offset of the high byte.
     * @return The parsed integer.
     */
    [[nodiscard]] std::uint16_t U16(std::size_t offset) const {
        const auto bytes = Slice(offset, 2).data_;
        return static_cast<std::uint16_t>((static_cast<unsigned>(bytes[0]) << 8) | bytes[1]);
    }

    /**
     * @brief Reads a signed big-endian 16-bit value.
     * @param offset Offset of the high byte.
     * @return The signed integer.
     */
    [[nodiscard]] std::int16_t I16(std::size_t offset) const {
        return std::bit_cast<std::int16_t>(U16(offset));
    }

    /**
     * @brief Reads an unsigned big-endian 32-bit value.
     * @param offset Offset of the high byte.
     * @return The parsed integer.
     */
    [[nodiscard]] std::uint32_t U32(std::size_t offset) const {
        const auto bytes = Slice(offset, 4).data_;
        return (static_cast<std::uint32_t>(bytes[0]) << 24) |
               (static_cast<std::uint32_t>(bytes[1]) << 16) |
               (static_cast<std::uint32_t>(bytes[2]) << 8) | bytes[3];
    }

private:

    /**
     * @brief Borrowed data for decoding one container or table.
     */
    std::span<const std::uint8_t> data_;
};

}

#endif
