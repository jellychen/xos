/**
 * @file bit-matrix.h
 * @brief Stores one bit per image pixel and exposes horizontal runs to the finder.
 */

#ifndef NXR_COMPONENTS_BARCODE_BIT_MATRIX_H
#define NXR_COMPONENTS_BARCODE_BIT_MATRIX_H

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace XOS::Barcode::Detail {

/**
 * @brief Owns packed, top-down rows. Writers initialize each word before reading it.
 */
class BitMatrix {
public:

    /**
     * @brief Allocates a packed image.
     * @param width Positive width in pixels.
     * @param height Positive height in pixels.
     */
    BitMatrix(int width, int height)
        : width_(width),
          height_(height),
          stride_((width + 31) / 32),
          words_(new std::uint32_t[static_cast<std::size_t>(stride_) * height]) {
    }

    /**
     * @brief Returns the image width in pixels.
     * @return Number of meaningful bits in each row.
     */
    [[nodiscard]] int Width() const noexcept {
        return width_;
    }

    /**
     * @brief Returns the image height in pixels.
     * @return Number of rows.
     */
    [[nodiscard]] int Height() const noexcept {
        return height_;
    }

    /**
     * @brief Gets the writable packed words of one row, least-significant bit first.
     * @param y Valid row index.
     * @return Pointer to the first word of the row.
     */
    [[nodiscard]] std::uint32_t* RowWords(int y) noexcept {
        return words_.get() + static_cast<std::size_t>(y) * stride_;
    }

    /**
     * @brief Tests a pixel using the current polarity.
     * @param x Valid column index.
     * @param y Valid row index.
     * @return True for a dark pixel.
     */
    [[nodiscard]] bool Get(int x, int y) const noexcept {
        const auto word = words_[static_cast<std::size_t>(y) * stride_ + (x >> 5)];
        return ((word >> (x & 31)) & 1u) != inverted_;
    }

    /**
     * @brief Toggles the interpretation of black and white without rewriting the image.
     */
    void Invert() noexcept {
        inverted_ = !inverted_;
    }

    /**
     * @brief Skips a run of pixels of the given color.
     * @param x First pixel of the run.
     * @param y Valid row index.
     * @param dark Color of the first pixel using the current polarity.
     * @return First pixel of the other color, or the width at the end of the row.
     */
    [[nodiscard]] int NextChange(int x, int y, bool dark) const noexcept {
        const auto* row     = words_.get() + static_cast<std::size_t>(y) * stride_;
        const auto  xorMask = dark != inverted_ ? UINT32_MAX : 0u;
        int         index   = x >> 5;
        auto        changes = (row[index] ^ xorMask) & (UINT32_MAX << (x & 31));
        while (changes == 0 && ++index < stride_) {
            changes = row[index] ^ xorMask;
        }
        return changes == 0 ? width_ : std::min(width_, index * 32 + std::countr_zero(changes));
    }

private:

    /**
     * @brief Dimensions in pixels and row spacing in 32-bit words.
     */
    int width_;
    int height_;
    int stride_;

    /**
     * @brief Packed, owned storage and the current logical polarity.
     */
    std::unique_ptr<std::uint32_t[]> words_;
    bool                             inverted_ = false;
};

}  // namespace XOS::Barcode::Detail

#endif  // NXR_COMPONENTS_BARCODE_BIT_MATRIX_H
