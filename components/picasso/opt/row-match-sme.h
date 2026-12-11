/**
 * @file row-match-sme.h
 * @brief Runtime-dispatched streaming vector verification on supported Apple processors.
 */

#ifndef XOS_PICASSO_OPT_ROW_MATCH_SME_H
#define XOS_PICASSO_OPT_ROW_MATCH_SME_H

#include <cstddef>
#include <cstdint>

#if defined(XOS_PICASSO_SME) && defined(__APPLE__) && defined(__aarch64__) && defined(__clang__)
#if __has_include(<arm_sme.h>) && !__is_identifier(__arm_locally_streaming)
#define XOS_PICASSO_CAN_MATCH_SME
#endif
#endif

namespace XOS::Picasso::Detail {
#if defined(XOS_PICASSO_CAN_MATCH_SME)

/**
 * @brief Checks whether the operating system allows streaming vector instructions.
 * @return True if the host advertises SME to this process.
 */
[[nodiscard]] bool SupportsRasterSme() noexcept;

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
