/**
 * @file planar-face.h
 * @brief Describes an indexed planar trim with optional source parameterization.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_PLANAR_FACE_H
#define TS_SOLID_TOPO_PLANAR_FACE_H

#include "solid/surface/plane.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief An exterior loop and disjoint interior loops referencing shared position indices.
 * @details Each ring omits the repeated closing corner. The exterior runs counterclockwise
 * when viewed from outside the material. Holes wind the other way.
 */
struct PlanarFace {
    /**
     * @brief Ordered outer ring and zero or more inner rings.
     */
    std::vector<std::uint32_t>              outer_;
    std::vector<std::vector<std::uint32_t>> holes_;

    /**
     * @brief Optional support plane and whether its normal opposes the outward face normal.
     * Absent support is inferred from the exterior winding.
     */
    std::optional<PlaneForm> plane_;
    bool                     reversed_ = false;
};

}

#endif
