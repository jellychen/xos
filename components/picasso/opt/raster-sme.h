/**
 * @file raster-sme.h
 * @brief Runtime-dispatched streaming vector raster kernels on supported Apple processors.
 */

#ifndef XOS_PICASSO_OPT_RASTER_SME_H
#define XOS_PICASSO_OPT_RASTER_SME_H

#include "../geometry/pixel-rect.h"

#include <span>
#include <cstddef>
#include <cstdint>

#if defined(XOS_PICASSO_SME) && defined(__APPLE__) && defined(__aarch64__) && defined(__clang__)
#if __has_include(<arm_sme.h>) && !__is_identifier(__arm_locally_streaming)
#define XOS_PICASSO_CAN_RASTER_SME
#endif
#endif

namespace XOS::Picasso::Detail {
#if defined(XOS_PICASSO_CAN_RASTER_SME)

/**
 * @brief Checks whether the operating system allows streaming vector instructions.
 * @return True if the host advertises SME to this process.
 */
[[nodiscard]] bool SupportsRasterSme() noexcept;

/**
 * @brief Writes a repeated source row or a constant color to visible destination pixels.
 * @param destination First writable pixel.
 * @param stride Destination pitch in words.
 * @param source First word of a disjoint immutable row, or null to fill with color.
 * @param width Visible words per row.
 * @param height Number of destination rows.
 * @param color Native pixel replicated when source is null.
 */
void WriteRasterSme(
    std::uint32_t*       destination,
    std::size_t          stride,
    const std::uint32_t* source,
    std::size_t          width,
    std::size_t          height,
    std::uint32_t        color) noexcept;

/**
 * @brief Fills disjoint full-coverage runs within one streaming-mode interval.
 * @param destination Raster base.
 * @param stride Physical row pitch in pixels.
 * @param runs Visible half-open rectangles inside the raster.
 * @param color Replacement pixel.
 */
void FillRunsSme(
    std::uint32_t*             destination,
    std::size_t                stride,
    std::span<const PixelRect> runs,
    std::uint32_t              color) noexcept;

/**
 * @brief Compares every pixel using the calling thread's streaming vector length.
 * @param source First visible source pixel.
 * @param stride Source stride in words.
 * @param reference First reference pixel.
 * @param referenceStride Reference stride, or zero to reuse a single row.
 * @param width Visible words per row.
 * @param height Number of visible rows.
 * @return True if the two visible rectangles are identical.
 */
[[nodiscard]] bool MatchRasterSme(
    const std::uint32_t* source,
    std::size_t          stride,
    const std::uint32_t* reference,
    std::size_t          referenceStride,
    std::size_t          width,
    int                  height) noexcept;

#endif
}

#endif
