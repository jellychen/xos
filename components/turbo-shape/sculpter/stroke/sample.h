/**
 * @file sample.h
 * @brief Describes one pressure sample in the local coordinate system of the sculpted mesh.
 */

#ifndef TS_SCULPTER_STROKE_SAMPLE_H
#define TS_SCULPTER_STROKE_SAMPLE_H

#include "surface/face.h"
#include <glm/vec3.hpp>

namespace XOS::TS::Sculpter {

/**
 * @brief Supplies an absolute brush hit and optional orientation or drag.
 */
struct Sample {
    /**
     * @brief Footprint center. Grab keeps the center of the first sample for the stroke.
     */
    glm::dvec3 center_{0.0};

    /**
     * @brief Direction of positive relief. Zero requests the weighted surface normal.
     */
    glm::dvec3 normal_{0.0};

    /**
     * @brief Total grab displacement from the initial hit, independent of the event rate.
     */
    glm::dvec3 drag_{0.0};

    /**
     * @brief Multiplier in [0, 1] applied after the radial falloff.
     */
    double pressure_ = 1.0;

    /**
     * @brief Signed rotation in radians for twist, pose and boundary handles.
     */
    double angle_ = 0.0;
    /** @brief Optional source polygon for surface-constrained stamps. */
    Surface::Face face_{};

    /** @brief Independent pen radius multiplier in (0, 1]. */
    double radius_scale_ = 1.0;

    /**
     * @brief Local unit vector towards the camera. Zero uses the tip normal for offline input.
     */
    glm::dvec3 view_{0.0};
    /** @brief Object-space screen right for view-oriented paint stamps. */
    glm::dvec3 right_{0.0};
};

}

#endif
