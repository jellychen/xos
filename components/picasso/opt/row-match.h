/**
 * @file row-match.h
 * @brief Lossless verification of rasters represented by one repeated scanline.
 */

#ifndef XOS_PICASSO_OPT_ROW_MATCH_H
#define XOS_PICASSO_OPT_ROW_MATCH_H

#include <cstddef>
#include <cstdint>
#include <span>

namespace XOS::Picasso {
class Image;
}

namespace XOS::Picasso::Detail {

/**
 * @brief Checks every visible word against its corresponding word in a template row.
 * @param pixels Raster storage, including any padding between rows.
 * @param stride Physical stride in words.
 * @param height Number of rows to verify.
 * @param row Read-only template containing exactly the visible width.
 * @return True if every visible pixel matches.
 */
[[nodiscard]] bool PixelsMatchRow(
    std::span<const std::uint32_t> pixels,
    std::size_t                    stride,
    int                            height,
    std::span<const std::uint32_t> row) noexcept;

/**
 * @brief Checks visible input pixels against a packed complete raster or one repeated row.
 * @param source Current input with any supported row stride.
 * @param saved Private reference with the same width and either one row or matching height.
 * @return True if filtering either representation yields the same pixels.
 */
[[nodiscard]] bool MatchesSavedPixels(const Image& source, const Image& saved) noexcept;

}

#endif
