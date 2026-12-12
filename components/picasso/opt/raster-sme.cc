/**
 * @file raster-sme.cc
 * @brief Predicated streaming-vector reads and writes on supported Apple processors.
 */

#include "raster-sme.h"

#if defined(XOS_PICASSO_CAN_RASTER_SME)
#include <arm_sve.h>
#include <sys/sysctl.h>

namespace XOS::Picasso::Detail {

/**
 * @brief Caches the operating system's hardware and streaming-state availability.
 * @return False on older operating systems or an unavailable feature query.
 */
bool SupportsRasterSme() noexcept {
    /**
     * @brief Reads the optional feature once using a baseline instruction sequence.
     * @return Whether streaming mode is available.
     */
    static const bool supported = [] {
        int         value = 0;
        std::size_t bytes = sizeof(value);
        return sysctlbyname("hw.optional.arm.FEAT_SME", &value, &bytes, nullptr, 0) == 0 &&
               bytes == sizeof(value) && value != 0;
    }();
    return supported;
}

namespace {

/**
 * @brief Fills or copies one visible row while already in streaming mode.
 * @tparam Copy Whether to load the immutable source row.
 * @param row Writable row with at least width words.
 * @param source Disjoint source when copying.
 * @param width Number of visible words.
 * @param solid Broadcast replacement pixel when filling.
 */
template <bool Copy>
__attribute__((always_inline, target("sme"))) inline void WriteRow(
    std::uint32_t*       row,
    const std::uint32_t* source,
    std::size_t          width,
    svuint32_t           solid) noexcept __arm_streaming {
    const auto  lanes = svcntw();
    const auto  all   = svptrue_b32();
    std::size_t x     = 0;
    for (; width - x >= 4 * lanes; x += 4 * lanes) {
        svst1(all, row + x, Copy ? svld1(all, source + x) : solid);
        svst1(all, row + x + lanes, Copy ? svld1(all, source + x + lanes) : solid);
        svst1(all, row + x + 2 * lanes, Copy ? svld1(all, source + x + 2 * lanes) : solid);
        svst1(all, row + x + 3 * lanes, Copy ? svld1(all, source + x + 3 * lanes) : solid);
    }

    /*
     * Predication keeps the final access inside a borrowed row even when its
     * last visible word immediately precedes padding or an unmapped page.
     */
    for (; x < width; x += lanes) {
        const auto tail =
            svwhilelt_b32(static_cast<std::uint64_t>(x), static_cast<std::uint64_t>(width));
        svst1(tail, row + x, Copy ? svld1(tail, source + x) : solid);
    }
}

}

/**
 * @brief Writes a repeated source row or a constant color to visible destination pixels.
 * @param destination First writable pixel.
 * @param stride Destination pitch in words.
 * @param source First word of a disjoint immutable row, or null to fill with color.
 * @param width Visible words per row.
 * @param height Number of destination rows.
 * @param color Native pixel replicated when source is null.
 */
__arm_locally_streaming __attribute__((target("sme"))) void WriteRasterSme(
    std::uint32_t*       destination,
    std::size_t          stride,
    const std::uint32_t* source,
    std::size_t          width,
    std::size_t          height,
    std::uint32_t        color) noexcept {
    const auto solid = svdup_u32(color);
    if (source) {
        for (std::size_t y = 0; y < height; ++y) {
            WriteRow<true>(destination + y * stride, source, width, solid);
        }
    } else {
        for (std::size_t y = 0; y < height; ++y) {
            WriteRow<false>(destination + y * stride, nullptr, width, solid);
        }
    }
}

/**
 * @brief Fills disjoint full-coverage runs within one streaming-mode interval.
 * @param destination Raster base.
 * @param stride Physical row pitch in pixels.
 * @param runs Visible half-open rectangles inside the raster.
 * @param color Replacement pixel.
 */
__arm_locally_streaming __attribute__((target("sme"))) void FillRunsSme(
    std::uint32_t*             destination,
    std::size_t                stride,
    std::span<const PixelRect> runs,
    std::uint32_t              color) noexcept {
    const auto solid = svdup_u32(color);
    for (const auto rect : runs) {
        const auto width = static_cast<std::size_t>(rect.right_ - rect.left_);
        for (int y = rect.top_; y < rect.bottom_; ++y) {
            WriteRow<false>(
                destination + static_cast<std::size_t>(y) * stride + rect.left_,
                nullptr,
                width,
                solid);
        }
    }
}

/**
 * @brief Accumulates all mismatching bits, including a predicated final partial vector.
 * @param source First visible word.
 * @param stride Physical source stride in words.
 * @param reference First reference word.
 * @param referenceStride Physical reference stride, including zero for repeated rows.
 * @param width Visible words per row.
 * @param height Number of rows.
 * @return True if no source bit differs from its reference.
 */
__arm_locally_streaming __attribute__((target("sme"))) bool MatchRasterSme(
    const std::uint32_t* source,
    std::size_t          stride,
    const std::uint32_t* reference,
    std::size_t          referenceStride,
    std::size_t          width,
    int                  height) noexcept {
    const auto lanes = svcntw();
    const auto all   = svptrue_b32();
    auto       d0 = svdup_u32(0), d1 = d0, d2 = d0, d3 = d0;
    for (int y = 0; y < height; ++y) {
        const auto* a = source + y * stride;
        const auto* b = reference + y * referenceStride;
        std::size_t x = 0;
        for (; width - x >= 4 * lanes; x += 4 * lanes) {
            d0 = svorr_x(all, d0, sveor_x(all, svld1(all, a + x), svld1(all, b + x)));
            d1 = svorr_x(
                all, d1, sveor_x(all, svld1(all, a + x + lanes), svld1(all, b + x + lanes)));
            d2 = svorr_x(
                all,
                d2,
                sveor_x(all, svld1(all, a + x + 2 * lanes), svld1(all, b + x + 2 * lanes)));
            d3 = svorr_x(
                all,
                d3,
                sveor_x(all, svld1(all, a + x + 3 * lanes), svld1(all, b + x + 3 * lanes)));
        }
        for (; x < width; x += lanes) {
            const auto active =
                svwhilelt_b32(static_cast<std::uint64_t>(x), static_cast<std::uint64_t>(width));
            d0 = svorr_x(all, d0, sveor_x(all, svld1(active, a + x), svld1(active, b + x)));
        }
    }
    return svorv(all, svorr_x(all, svorr_x(all, d0, d1), svorr_x(all, d2, d3))) == 0;
}

}
#endif
