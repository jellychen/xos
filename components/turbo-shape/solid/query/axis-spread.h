/**
 * @file axis-spread.h
 * @brief Sampled coverage about an oriented line.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_AXIS_SPREAD_H
#define TS_SOLID_QUERY_AXIS_SPREAD_H

#include "face-surface.h"

namespace XOS::TS::Solid {

/**
 * @brief Measurements across every selected face.
 */
struct AxisSpread {
    /**
     * @brief Minimum and maximum distances from sampled points to the axis.
     */
    double near_ = 0., far_ = 0.;

    /**
     * @brief Largest unsampled azimuth interval in radians.
     */
    double gap_ = 0.;

    /**
     * @brief Largest absolute dot product of a unit normal with the axis.
     */
    double lean_ = 0.;
};

/**
 * @brief Measures radial spread, uncovered angle and normal lean of selected faces.
 * @param body Original solid.
 * @param faces Selected face indices.
 * @param axis Measurement axis.
 * @return Sampled statistics or no value on invalid geometry.
 */
[[nodiscard]] std::optional<AxisSpread>
FacesAboutAxis(const Body& body, std::span<const std::size_t> faces, const RotationAxis& axis);

}

#endif
