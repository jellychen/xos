/**
 * @file pair.h
 * @brief Two-lane double-precision projected triangle tests for segment and nearest-hit queries.
 */

#ifndef TS_OCCLUSION_PAIR_H
#define TS_OCCLUSION_PAIR_H

#include "local-ray.h"
#include "triangle.h"

#include <array>

#if defined(__ARM_NEON) && defined(__aarch64__)
#include <arm_neon.h>

namespace XOS::TS::Detail {

/**
 * @brief Shears the corresponding corners of two triangles into a shared ray frame.
 * @tparam Z Dominant direction component selected once for both lanes.
 * @param ray Model-space ray with precomputed shear ratios.
 * @param left Original corner of the first triangle.
 * @param right Corresponding corner of the next triangle.
 * @return Two transverse coordinates and one unscaled depth for each lane.
 */
template <int Z>
[[nodiscard]] inline std::array<float64x2_t, 3>
ProjectCorners(const LocalRay& ray, glm::vec3 left, glm::vec3 right) noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    /*
     * Fixed component indices avoid spilling a corner for dynamic axis selection.
     * Use the same separate products and differences as the scalar projection.
     */
    constexpr int     kX    = (Z + 1) % 3;
    constexpr int     kY    = (Z + 2) % 3;
    const float64x2_t x     = {left[kX], right[kX]};
    const float64x2_t y     = {left[kY], right[kY]};
    const float64x2_t z     = {left[Z], right[Z]};
    const auto        depth = vsubq_f64(z, vdupq_n_f64(ray.origin_[Z]));
    const auto        dx    = vsubq_f64(x, vdupq_n_f64(ray.origin_[kX]));
    const auto        dy    = vsubq_f64(y, vdupq_n_f64(ray.origin_[kY]));
    return {
        vsubq_f64(dx, vmulq_n_f64(depth, ray.shear_x_)),
        vsubq_f64(dy, vmulq_n_f64(depth, ray.shear_y_)),
        depth};
}

/**
 * @brief Solves the two-sided edge equations for a consecutive pair of triangles.
 * @tparam Z Dominant axis in [0, 3).
 * @param ray Local ray and projection coefficients.
 * @param left First face, represented by the low result bit.
 * @param right Second face, represented by the high result bit.
 * @param distances Two writable parameter slots, valid only for set result bits.
 * @return Two candidate bits before testing the current nearest distance.
 */
template <int Z>
[[nodiscard]] inline unsigned IntersectPair(
    const LocalRay&          ray,
    const OcclusionTriangle& left,
    const OcclusionTriangle& right,
    double*                  distances) noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    /*
     * A fused difference of products could break antisymmetry on shared edges.
     * Inclusive signs preserve exact zero edges and both winding directions.
     */
    const auto a           = ProjectCorners<Z>(ray, left.a_, right.a_);
    const auto b           = ProjectCorners<Z>(ray, left.b_, right.b_);
    const auto c           = ProjectCorners<Z>(ray, left.c_, right.c_);
    const auto u           = vsubq_f64(vmulq_f64(b[0], c[1]), vmulq_f64(b[1], c[0]));
    const auto v           = vsubq_f64(vmulq_f64(c[0], a[1]), vmulq_f64(c[1], a[0]));
    const auto w           = vsubq_f64(vmulq_f64(a[0], b[1]), vmulq_f64(a[1], b[0]));
    const auto low         = vminq_f64(u, vminq_f64(v, w));
    const auto high        = vmaxq_f64(u, vmaxq_f64(v, w));
    const auto sameSign    = vorrq_u64(vcgezq_f64(low), vclezq_f64(high));
    const auto determinant = vaddq_f64(vaddq_f64(u, v), w);
    const auto valid       = vbicq_u64(sameSign, vceqzq_f64(determinant));
    const auto mask =
        static_cast<unsigned>((vgetq_lane_u64(valid, 0) & 1) | (vgetq_lane_u64(valid, 1) & 2));
    if (!mask) {
        return 0;
    }

    /*
     * Replace the divisor in a rejected lane so a parallel neighbor never
     * causes division by zero. The caller consumes only the selected lanes.
     */
    const auto divisor = vbslq_f64(valid, determinant, vdupq_n_f64(1));
    const auto numerator =
        vaddq_f64(vaddq_f64(vmulq_f64(u, a[2]), vmulq_f64(v, b[2])), vmulq_f64(w, c[2]));
    vst1q_f64(distances, vmulq_n_f64(vdivq_f64(numerator, divisor), ray.scale_z_));
    return mask;
}

}

#endif

#endif
