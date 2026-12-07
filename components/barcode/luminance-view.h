/**
 * @file luminance-view.h
 * @brief Borrows top-down luminance rows for QR thresholding.
 */

#ifndef NXR_COMPONENTS_BARCODE_LUMINANCE_VIEW_H
#define NXR_COMPONENTS_BARCODE_LUMINANCE_VIEW_H

#include <cstddef>
#include <cstdint>

namespace XOS::Barcode::Detail {

/**
 * @brief Views validated rows of one-byte luminance pixels.
 */
struct LuminanceView {
    /**
     * @brief First byte of the first row.
     */
    const std::uint8_t* pixels_;

    /**
     * @brief Dimensions in pixels.
     */
    int width_;
    int height_;

    /**
     * @brief Distance between consecutive row starts in bytes.
     */
    std::size_t row_bytes_;

    /**
     * @brief Gets a row without copying pixels.
     * @param y Validated row index.
     * @return Borrowed pointer to the first pixel in the row.
     */
    [[nodiscard]] const std::uint8_t* Row(int y) const noexcept {
        return pixels_ + static_cast<std::size_t>(y) * row_bytes_;
    }
};

}  // namespace XOS::Barcode::Detail

#endif  // NXR_COMPONENTS_BARCODE_LUMINANCE_VIEW_H
