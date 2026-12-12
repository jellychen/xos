/**
 * @file fill.h
 * @brief Native word fill for solid raster spans and contiguous clears.
 */
#ifndef XOS_PICASSO_OPT_FILL_H
#define XOS_PICASSO_OPT_FILL_H

#include <algorithm>
#include <cstdint>
#include <span>

namespace XOS::Picasso::Detail {

/**
 * @brief Writes a constant pixel across any aligned or unaligned word span.
 * @param output Writable span, including an empty span.
 * @param color Native ARGB word.
 */
void FillPixels(std::span<std::uint32_t> output, std::uint32_t color) noexcept;

/**
 * @brief Replace a nonempty scanline interval with bounded overlapping stores.
 * @param first First writable pixel in this row.
 * @param width Positive number of contiguous destination pixels.
 * @param color Premultiplied replacement color.
 */
inline void FillRun(std::uint32_t* first, std::size_t width, std::uint32_t color) noexcept {
    /*
     * Pair fixed-size stores at the two ends of a short span. Each store
     * stays inside the interval and a shared middle receives the same word.
     */
    auto* const end = first + width;
    if (width >= 32) {
        if (width > 64) {
            FillPixels({first, width}, color);
            return;
        }
        std::fill_n(first, 32, color);
        std::fill_n(end - 32, 32, color);
    } else if (width >= 16) {
        std::fill_n(first, 16, color);
        std::fill_n(end - 16, 16, color);
    } else if (width >= 8) {
        std::fill_n(first, 8, color);
        std::fill_n(end - 8, 8, color);
    } else if (width >= 4) {
        std::fill_n(first, 4, color);
        std::fill_n(end - 4, 4, color);
    } else {
        first[0]         = color;
        first[width / 2] = color;
        end[-1]          = color;
    }
}

/**
 * @brief Fills a strided rectangle, keeping every padding word unchanged.
 * @param output Storage starting at the first pixel of the rectangle.
 * @param stride Distance in words between adjacent rows.
 * @param width Visible columns.
 * @param height Visible rows.
 * @param color Replicated native pixel.
 */
void FillPixelRows(
    std::span<std::uint32_t> output,
    std::size_t              stride,
    std::size_t              width,
    std::size_t              height,
    std::uint32_t            color) noexcept;

/**
 * @brief Copies an opaque or source-replacement row into independent visible destination rows.
 * @param output Writable pixels starting at the first destination column.
 * @param stride Word distance between destination rows.
 * @param row Immutable source pixels, disjoint from the target.
 * @param height Number of destination rows.
 */
void RepeatPixelRow(
    std::span<std::uint32_t>       output,
    std::size_t                    stride,
    std::span<const std::uint32_t> row,
    std::size_t                    height) noexcept;

}
#endif
