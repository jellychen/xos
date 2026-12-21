/**
 * @file slabs.h
 * @brief Four-sibling ray intervals with a full precision fallback for extreme rays.
 */

#ifndef TS_OCCLUSION_SLABS_H
#define TS_OCCLUSION_SLABS_H

#include "local-ray.h"
#include "node.h"

#include <algorithm>
#include <limits>

#if defined(__ARM_NEON) && defined(__aarch64__)
#include <arm_neon.h>
#elif defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#endif

namespace XOS::TS::Detail {

/**
 * @brief Intersects four child boxes with a closed ray interval in double precision.
 * @param node Consecutive child bounds.
 * @param ray Unscaled local ray.
 * @param limit Current maximum ray parameter.
 * @param entries Output lower bounds for near-first traversal.
 * @return Bit mask of intersected, populated children.
 */
[[nodiscard]] inline unsigned
WideSlabs(const OcclusionNode& node, const LocalRay& ray, double limit, float* entries) noexcept {
    /*
     * Only extreme magnitudes need scalar divisions. Explicit parallel slabs
     * keep a ray on the box boundary without forming zero times infinity.
     */
    unsigned mask = 0;
    for (unsigned lane = 0; lane < 4; ++lane) {
        double near = 0;
        double far  = limit;
        for (int axis = 0; axis < 3; ++axis) {
            const double low       = node.low_[axis][lane] - ray.origin_[axis];
            const double high      = node.high_[axis][lane] - ray.origin_[axis];
            const double direction = ray.direction_[axis];
            if (direction == 0) {
                if (low > 0 || high < 0) {
                    far = -1;
                    break;
                }
                continue;
            }
            const double a = low / direction;
            const double b = high / direction;
            near           = std::max(near, std::min(a, b));
            far            = std::min(far, std::max(a, b));
        }
        entries[lane] = static_cast<float>(near);
        mask |= unsigned(near <= far) << lane;
    }
    return mask & node.mask_;
}

/**
 * @brief Tests all four siblings using the same slab operations on each platform.
 * @param node Aligned structure of arrays holding four bounds.
 * @param ray Precomputed reciprocal and origin rounding error.
 * @param limit Inclusive far parameter for box culling.
 * @param entries Four approximate lower bounds for child ordering only.
 * @return Live child bits, conservatively including grazing intersections.
 */
[[nodiscard]] inline unsigned
Slabs(const OcclusionNode& node, const LocalRay& ray, double limit, float* entries) noexcept {
    if (ray.wide_) {
        return WideSlabs(node, ray, limit, entries);
    }

    /*
     * Expand the far interval for rounding in subtraction, reciprocal and product.
     * For a parallel axis only the origin test matters. A failed lane keeps a
     * negative far limit through all subsequent minima.
     */
    [[maybe_unused]] constexpr float kGuard = 1 + 8 * std::numeric_limits<float>::epsilon();
#if defined(__ARM_NEON) && defined(__aarch64__)
    auto near = vdupq_n_f32(0);
    auto far  = vdupq_n_f32(static_cast<float>(limit));
    for (int axis = 0; axis < 3; ++axis) {
        /*
         * Direction sign determines the entry plane for all four children.
         * Fused multiply-add folds the rounded-origin allowance into each distance.
         */
        const auto inverse = ray.inverse_[axis];
        const auto entry   = vld1q_f32(inverse < 0 ? node.high_[axis] : node.low_[axis]);
        const auto exit    = vld1q_f32(inverse < 0 ? node.low_[axis] : node.high_[axis]);
        const auto base    = vdupq_n_f32(ray.base_[axis]);
        if (inverse == 0) {
            const auto inside = vandq_u32(vcleq_f32(entry, base), vcgeq_f32(exit, base));
            far               = vbslq_f32(inside, far, vdupq_n_f32(-1));
            continue;
        }
        const auto error = vdupq_n_f32(ray.error_[axis]);
        near = vmaxq_f32(near, vfmaq_n_f32(vnegq_f32(error), vsubq_f32(entry, base), inverse));
        far  = vminq_f32(far, vfmaq_n_f32(error, vsubq_f32(exit, base), inverse));
    }
    vst1q_f32(entries, near);
    const uint32x4_t bits = {1, 2, 4, 8};
    const auto       hit  = vcleq_f32(near, vmulq_n_f32(far, kGuard));
    return vaddvq_u32(vandq_u32(hit, bits)) & node.mask_;
#elif defined(__SSE2__) || defined(_M_X64)
    auto near = _mm_setzero_ps();
    auto far  = _mm_set1_ps(static_cast<float>(limit));
    for (int axis = 0; axis < 3; ++axis) {
        const auto base = _mm_set1_ps(ray.base_[axis]);
        const auto low  = _mm_sub_ps(_mm_load_ps(node.low_[axis]), base);
        const auto high = _mm_sub_ps(_mm_load_ps(node.high_[axis]), base);
        if (ray.inverse_[axis] == 0) {
            const auto inside = _mm_and_ps(
                _mm_cmple_ps(low, _mm_setzero_ps()), _mm_cmpge_ps(high, _mm_setzero_ps()));
            far = _mm_or_ps(_mm_and_ps(inside, far), _mm_andnot_ps(inside, _mm_set1_ps(-1)));
            continue;
        }
        const auto reciprocal = _mm_set1_ps(ray.inverse_[axis]);
        const auto error      = _mm_set1_ps(ray.error_[axis]);
        const auto a          = _mm_mul_ps(low, reciprocal);
        const auto b          = _mm_mul_ps(high, reciprocal);
        near                  = _mm_max_ps(near, _mm_sub_ps(_mm_min_ps(a, b), error));
        far                   = _mm_min_ps(far, _mm_add_ps(_mm_max_ps(a, b), error));
    }
    _mm_storeu_ps(entries, near);
    return _mm_movemask_ps(_mm_cmple_ps(near, _mm_mul_ps(far, _mm_set1_ps(kGuard)))) & node.mask_;
#else
    return WideSlabs(node, ray, limit, entries);
#endif
}

}

#endif
