/**
 * @file byte-reader.h
 * @brief Reads byte spans and endian scalars from borrowed fixed-size storage.
 */

#ifndef COMMON_MEMORY_BYTE_READER_H
#define COMMON_MEMORY_BYTE_READER_H

#include "endian.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace XOS::Common {

/**
 * @brief Bounds-checked cursor over borrowed bytes.
 * @details Source memory must outlive the reader and every returned span.
 *          Failed operations leave the cursor unchanged.
 */
class ByteReader final {
public:

    /**
     * @brief Borrow a complete input range and start at offset zero.
     * @param bytes Input bytes to borrow.
     */
    explicit constexpr ByteReader(std::span<const std::uint8_t> bytes) noexcept : bytes_(bytes) {
    }

    /**
     * @brief Return the current cursor offset.
     * @return Bytes consumed or skipped since the start of the input.
     */
    [[nodiscard]] constexpr std::size_t Offset() const noexcept {
        return offset_;
    }

    /**
     * @brief Inspect the bytes following the cursor without consuming them.
     * @return Remaining borrowed bytes.
     */
    [[nodiscard]] constexpr std::span<const std::uint8_t> Remaining() const noexcept {
        return bytes_.subspan(offset_);
    }

    /**
     * @brief Move the cursor to an absolute offset, including the end of the input.
     * @param offset Byte offset from the beginning.
     * @return True when the requested position was valid.
     */
    constexpr bool Seek(std::size_t offset) noexcept {
        if (offset > bytes_.size()) {
            return false;
        }
        offset_ = offset;
        return true;
    }

    /**
     * @brief Advance the cursor by a byte count.
     * @param count Bytes to skip.
     * @return True when all requested bytes fit.
     */
    constexpr bool Skip(std::size_t count) noexcept {
        if (count > bytes_.size() - offset_) {
            return false;
        }
        offset_ += count;
        return true;
    }

    /**
     * @brief Inspect a prefix of the remaining bytes without advancing.
     * @param count Required number of bytes.
     * @return Borrowed span or no value if the count exceeds the remaining input.
     */
    [[nodiscard]] constexpr std::optional<std::span<const std::uint8_t>> Peek(
        std::size_t count) const noexcept {
        const auto available = Remaining();
        if (count > available.size()) {
            return std::nullopt;
        }
        return available.first(count);
    }

    /**
     * @brief Read and advance past a byte slice while retaining zero-copy access to it.
     * @param count Required number of bytes.
     * @return Borrowed span or no value when the requested bytes do not all fit.
     */
    [[nodiscard]] constexpr std::optional<std::span<const std::uint8_t>> Read(
        std::size_t count) noexcept {
        const auto slice = Peek(count);
        if (slice) {
            offset_ += count;
        }
        return slice;
    }

    /**
     * @brief Decode and consume one little-endian scalar.
     * @tparam T Integer or IEEE floating-point target type.
     * @return Decoded scalar or no value when it would extend beyond the input.
     */
    template <Detail::BinaryScalar T>
    [[nodiscard]] constexpr std::optional<T> ReadLittle() noexcept {
        const auto scalar = ReadLittleEndian<T>(Remaining());
        if (scalar) {
            offset_ += sizeof(T);
        }
        return scalar;
    }

    /**
     * @brief Decode and consume one big-endian scalar.
     * @tparam T Integer or IEEE floating-point target type.
     * @return Decoded scalar or no value when it would extend beyond the input.
     */
    template <Detail::BinaryScalar T>
    [[nodiscard]] constexpr std::optional<T> ReadBig() noexcept {
        const auto scalar = ReadBigEndian<T>(Remaining());
        if (scalar) {
            offset_ += sizeof(T);
        }
        return scalar;
    }

private:

    /**
     * @brief Complete borrowed input.
     */
    std::span<const std::uint8_t> bytes_;

    /**
     * @brief Index of the next byte to read.
     */
    std::size_t offset_ = 0;
};

}  // namespace XOS::Common

#endif  // COMMON_MEMORY_BYTE_READER_H
