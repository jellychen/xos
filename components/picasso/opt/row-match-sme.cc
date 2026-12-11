/**
 * @file row-match-sme.cc
 * @brief Exact raster comparisons with predicated streaming vector loads.
 */

#include "row-match-sme.h"

#if defined(XOS_PICASSO_CAN_MATCH_SME)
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
