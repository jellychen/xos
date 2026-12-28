/**
 * @file outline-stretch.h
 * @brief Describes a view-dependent portion of a boundary edge.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_OUTLINE_STRETCH_H
#define TS_SOLID_QUERY_OUTLINE_STRETCH_H

#include <array>
#include <cstddef>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Contiguous outline interval in the owning edge's parameter space.
 */
struct OutlineStretch {
    /**
     * @brief Edge index in the queried snapshot.
     */
    std::size_t edge_ = 0;

    /**
     * @brief Increasing native limits.
     */
    glm::dvec2 range_{};

    /**
     * @brief World points evaluated at the two limits.
     */
    std::array<glm::dvec3, 2> ends_{};

    /**
     * @brief Both limits coincide with the full edge interval.
     */
    bool whole_ = false;
};

}

#endif
