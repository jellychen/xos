/**
 * @file assembly-face.h
 * @brief Groups the loops and affine chart of an editable face.
 * @details C++20 adaptation of SolidCraft and SolidCore. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_ASSEMBLY_FACE_H
#define TS_SOLID_HELD_ASSEMBLY_FACE_H

#include "assembly-use.h"
#include "solid/surface/plane.h"

#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief Describes an oriented plane, its exterior ring and any interior rings.
 */
struct AssemblyFace {
    /**
     * @brief Natural support and whether its normal points away from the material.
     */
    PlaneForm plane_;
    bool      natural_out_ = true;

    /**
     * @brief Rings seen from outside, exterior counterclockwise followed by clockwise holes.
     */
    std::vector<std::vector<AssemblyUse>> loops_;

    /**
     * @brief Optional original bounds as two UV points, low then high, grown by new trims.
     */
    std::optional<std::array<glm::dvec2, 2>> domain_{};
};

}

#endif
