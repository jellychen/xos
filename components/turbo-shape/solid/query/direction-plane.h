/**
 * @file direction-plane.h
 * @brief Shared direction-to-sketch conversion.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_DIRECTION_PLANE_H
#define TS_SOLID_QUERY_DIRECTION_PLANE_H

#include "solid/surface/plane.h"

#include <optional>

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Builds the sketch axes used by SolidCraft Plane::from_normal.
 * @param origin Sketch origin.
 * @param direction Requested normal, normalized with the sketch length threshold.
 * @return Orthonormal sketch or no value on invalid input.
 */
[[nodiscard]] std::optional<PlaneForm> DirectionPlane(
    glm::dvec3 origin,
    glm::dvec3 direction) noexcept;

}
}

#endif
