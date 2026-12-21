/**
 * @file scalar-curve.h
 * @brief FBX animation keys in source ticks and linear playback order.
 */

#ifndef NXR_RENDER_ASSET_FBX_SCALAR_CURVE_H
#define NXR_RENDER_ASSET_FBX_SCALAR_CURVE_H

#include "element.h"

namespace XOS::Nerion::Detail::fbx {

/**
 * @brief Store a single FBX transform axis or morph percentage curve.
 */
struct ScalarCurve {
    /**
     * @brief Increasing key times retained as exact integer KTime ticks.
     */
    std::vector<std::int64_t> times_;

    /**
     * @brief Scalar samples in the authored axis or morph percentage units.
     */
    std::vector<double> values_;

    /**
     * @brief Evaluate between keys with the linear interpolation used by Three.js r187.
     * @param time Sample time on the source FBX timeline in KTime ticks.
     * @return Interpolated scalar, clamped to the endpoint samples.
     */
    [[nodiscard]] double Sample(double time) const;
};

/**
 * @brief Decode and validate a connected FBX AnimationCurve record.
 * @param element Source scalar curve.
 * @return Curve with duplicate timestamps consolidated to their last sample.
 */
[[nodiscard]] ScalarCurve ReadScalarCurve(const Element& element);

}  // namespace XOS::Nerion::Detail::fbx
#endif
