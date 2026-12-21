/**
 * @file placed-body.h
 * @brief Locates a shared solid in assembly space without copying its boundary.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_ASM_PLACED_BODY_H
#define TS_SOLID_ASM_PLACED_BODY_H

#include <cstddef>
#include <glm/mat4x4.hpp>

namespace XOS::TS::Solid {

/**
 * @brief One occurrence of a solid after composing all ancestor placements.
 */
struct PlacedBody {
    /**
     * @brief Local index in Geometry::bodies_ and world map applied as transform * point.
     */
    std::size_t body_ = 0;
    glm::dmat4  transform_{1.};
};

}

#endif
