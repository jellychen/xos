/**
 * @file raster-pages.h
 * @brief Page alignment and copy-on-write transfer for private native rasters.
 */

#ifndef XOS_PICASSO_PLATFORM_APPLE_RASTER_PAGES_H
#define XOS_PICASSO_PLATFORM_APPLE_RASTER_PAGES_H

#include <cstddef>
#include <cstdint>
#include <span>

namespace XOS::Picasso::Detail {

/**
 * @brief Chooses page alignment for large rasters eligible for copy-on-write transfer.
 * @param words Number of visible native pixels.
 * @return Required base alignment in bytes, at least 64.
 */
[[nodiscard]] std::size_t RasterPageAlignment(std::size_t words) noexcept;

/**
 * @brief Copies complete owned pages with independent write semantics and copies any tail.
 * @param input Packed pixels of a stable private filter result.
 * @param output Equally sized, disjoint, privately owned destination.
 * @param probes Counts transfers between optional mapping probes.
 * @param writablePage One-based hint for a frequently edited destination page.
 * @return Whether the complete transfer succeeded.
 */
[[nodiscard]] bool CopyRasterPages(
    std::span<const std::uint32_t> input,
    std::span<std::uint32_t>       output,
    unsigned&                      probes,
    std::size_t&                   writablePage) noexcept;

}

#endif
