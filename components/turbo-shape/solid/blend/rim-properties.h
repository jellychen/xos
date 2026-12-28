/**
 * @file rim-properties.h
 * @brief Measures the oriented faces of a circular chamfer before sewing.
 * @details Adapted from NVIDIA USD BRep SmBrep.cpp. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_RIM_PROPERTIES_H
#define TS_SOLID_BLEND_RIM_PROPERTIES_H

#include "solid/query/face-integrals.h"

#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief Unit-density properties of a chamfered cylinder in its local frame.
 * @details Retains small off-axis first moments from the approximated contact rails.
 * The result describes a candidate and does not certify a sewn body.
 */
struct RimProperties {
    /**
     * @brief Integrated contributions in native face order and their ordered sum.
     */
    std::vector<FaceIntegrals> faces_;
    FaceIntegrals              total_;

    /**
     * @brief Computes the material centroid relative to the cylinder base.
     * @return Volume first moments divided by positive volume, absent on invalid data.
     */
    [[nodiscard]] std::optional<glm::dvec3> Centroid() const noexcept;

    /**
     * @brief Traces and measures a full cylindrical stock with at least one chamfer.
     * @param radius Outer radius before the cuts.
     * @param height Total stock height along positive Z.
     * @param lower Equal setback at Z zero, or zero to keep that rim.
     * @param upper Equal setback at the far end, or zero to keep that rim.
     * @param estimatedArea Error scale from the full bounding box. Zero uses the stock box.
     * @return All face integrals or no result on invalid input or integration failure.
     */
    [[nodiscard]] static std::optional<RimProperties>
    Compute(double radius, double height, double lower, double upper, double estimatedArea = 0.);
};

namespace Detail {
struct RimFace;

/**
 * @brief Integrates an existing set of oriented contact loops without retracing the rails.
 * @param faces Complete set of faces in native accumulation order.
 * @param estimatedArea Positive integration scale.
 * @return Ordered integrals or no result for invalid boundaries.
 */
[[nodiscard]] std::optional<RimProperties> MeasureRims(
    std::span<const RimFace> faces,
    double                   estimatedArea);
}

}

#endif
