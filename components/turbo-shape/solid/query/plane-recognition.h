/**
 * @file plane-recognition.h
 * @brief Recognizes a plane with the parameter speeds of a NURBS patch.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SmPlane. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_PLANE_RECOGNITION_H
#define TS_SOLID_QUERY_PLANE_RECOGNITION_H

#include "solid/surface/surface.h"

namespace XOS::TS::Solid {

/**
 * @brief Stores the analytic frame independently of the native parameter speeds.
 */
struct ParametricPlane {
    /**
     * @brief Plane origin at UV zero and unit directions of increasing U and V.
     */
    PlaneForm frame_;

    /**
     * @brief World lengths per unit of the two native parameters.
     */
    glm::dvec2 scale_;
};

/**
 * @brief Tests the native corners, normals and ten positions against a candidate plane.
 * @param surface Tensor patch to inspect without modifying it.
 * @param angleScale Nonnegative multiplier of the angular tolerance in degrees.
 * @return Analytic frame and scales or no value for a failed or singular fit.
 * @details A sampled match does not certify coplanarity of the complete control net.
 */
[[nodiscard]] std::optional<ParametricPlane> RecognizePlane(
    const Surface& surface,
    double         angleScale = 1.) noexcept;

}

#endif
