/**
 * @file face-plane.h
 * @brief Freeze a world-space support plane for a radial knife gesture.
 */
#ifndef TS_SURFACE_OPERATOR_KNIFE_FACE_PLANE_H
#define TS_SURFACE_OPERATOR_KNIFE_FACE_PLANE_H

#include "stroke.h"

namespace XOS::TS::Surface::KnifeOps {

/** @brief Use world units even when the object carries non-uniform scale. */
struct FacePlane {
    glm::dvec3 center_;
    glm::dvec3 normal_;
    glm::dmat4 world_to_clip_;
    glm::dmat4 local_to_world_;
    glm::vec2 viewport_;

    /** @brief Project a regular contour with vertex zero at the cursor-plane intersection. */
    [[nodiscard]] Stroke Contour(glm::vec2 cursor, int sides) const;
};

}
#endif
