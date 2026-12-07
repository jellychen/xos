/**
 * @file byte-writer.h
 * @brief Writes byte spans and scalars into a caller-owned fixed-size buffer.
 */

#ifndef COMMON_MEMORY_BYTE_WRITER_H
#define COMMON_MEMORY_BYTE_WRITER_H

#include "endian.h"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace XOS::Common {

/**
 * @brief Cursor for bounded writes with explicit byte order.
 * @details Destination memory must outlive the writer. An operation that does not fit
 *          preserves all bytes and the cursor position.
 */
class ByteWriter final {
public:

    /**
     * @brief Borrow a writable range and start at offset zero.
     * @param bytes Destination bytes.
     */
    explicit ByteWriter(std::span<std::uint8_t> bytes) noexcept : bytes_(bytes) {
    }

    /**
     * @brief Return the number of bytes written.
     * @return Current output offset.
     */
    [[nodiscard]] std::size_t Size() const noexcept {
        return offset_;
    }

    /**
     * @brief Borrow the written prefix of the destination buffer.
     * @return Read-only view of the bytes already emitted.
     */
    [[nodiscard]] std::span<const std::uint8_t> Written() const noexcept {
        return bytes_.first(offset_);
    }

    /**
     * @brief Append the entire input range, allowing overlapping memory.
     * @param source Borrowed source bytes.
     * @return True when all bytes fit in the remaining space.
     */
    bool Write(std::span<const std::uint8_t> source) noexcept {
        if (source.size() > bytes_.size() - offset_) {
            return false;
        }
        // A zero-size view can contain null pointers. Skip memmove in that case.
        if (!source.empty()) {
            std::memmove(bytes_.data() + offset_, source.data(), source.size());
            offset_ += source.size();
        }
        return true;
    }

    /**
     * @brief Append a little-endian scalar.
     * @tparam T Integer or IEEE floating-point type.
     * @param value Scalar to encode.
     * @return True when its entire representation fits.
     */
    template <Detail::BinaryScalar T>
    bool WriteLittle(T value) noexcept {
        return WriteScalar<T, true>(value);
    }

    /**
     * @brief Append a big-endian scalar.
     * @tparam T Integer or IEEE floating-point type.
     * @param value Scalar to encode.
     * @return True when its entire representation fits.
     */
    template <Detail::BinaryScalar T>
    bool WriteBig(T value) noexcept {
        return WriteScalar<T, false>(value);
    }

private:

    /**
     * @brief Write an unaligned scalar in the chosen byte order.
     * @tparam T Scalar type.
     * @tparam LittleEndian True when the least significant byte comes first.
     * @param value Scalar to encode.
     * @return True when its complete encoding was written.
     */
    template <Detail::BinaryScalar T, bool LittleEndian>
    bool WriteScalar(T value) noexcept {
        if (sizeof(T) > bytes_.size() - offset_) {
            return false;
        }
        // Move each byte from the scalar's bit pattern into its on-disk position.
        const auto bits = static_cast<std::uint64_t>(std::bit_cast<Detail::EndianBits<T>>(value));
        for (std::size_t index = 0; index < sizeof(T); ++index) {
            const auto shift        = 8 * (LittleEndian ? index : sizeof(T) - index - 1);
            bytes_[offset_ + index] = static_cast<std::uint8_t>(bits >> shift);
        }
        offset_ += sizeof(T);
        return true;
    }

    /**
     * @brief Borrowed writable output buffer.
     */
    std::span<std::uint8_t> bytes_;

    /**
     * @brief Number of bytes already written.
     */
    std::size_t offset_ = 0;
};

}  // namespace XOS::Common

#endif  // COMMON_MEMORY_BYTE_WRITER_H
