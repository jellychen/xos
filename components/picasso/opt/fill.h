/**
 * @file fill.h
 * @brief Native word fill for solid raster spans and contiguous clears.
 */
#ifndef XOS_PICASSO_OPT_FILL_H
#define XOS_PICASSO_OPT_FILL_H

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
