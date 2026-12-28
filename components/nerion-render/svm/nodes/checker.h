/**
 * @file checker.h
 * @brief Shared cell-boundary convention for compiled and sampled checker fields.
 */

#ifndef NXR_RENDER_SVM_NODES_CHECKER_H
#define NXR_RENDER_SVM_NODES_CHECKER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Apply after the authored scale and before flooring each axis.
 * @details The addition is rounded before multiplication. In particular
 * the upper edge of the first positive cell remains inside that cell.
 */
inline constexpr float kCheckerBias   = 1.e-6f;
inline constexpr float kCheckerShrink = 0.999999f;

/**
 * @brief Express a two-cell repeat in the native texture transform.
 * @param origin Translation in scaled checker cells.
 * @return Normalized origin preserving the first positive cell boundary.
 */
[[nodiscard]] constexpr float CheckerOrigin(float origin) noexcept {
    /*
     * Anchor at one before halving. Folding the exact decimal bias into
     * the matrix instead would round the first boundary back up to one.
     */
    constexpr float edge = (1.f + kCheckerBias) * kCheckerShrink;
    return (origin * kCheckerShrink + (edge - kCheckerShrink)) * 0.5f;
}

}

#endif
