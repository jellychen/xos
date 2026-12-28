/**
 * @file surface-seed.h
 * @brief Specifies the starting coordinates and admissible part of a tensor surface.
 */

#ifndef TS_SOLID_QUERY_SURFACE_SEED_H
#define TS_SOLID_QUERY_SURFACE_SEED_H

#include "solid/surface/surface.h"

#include <array>
#include <optional>

namespace XOS::TS::Solid {

/**
 * @brief Borrows one surface for the duration of a local search.
 */
struct SurfaceSeed {
    /**
     * @brief Validated tensor product patch.
     */
    const Surface& surface_;

    /**
     * @brief Initial U and V inside the search rectangle.
     */
    glm::dvec2 uv_;

    /**
     * @brief Optional pair of increasing intervals in U then V. Both default to the natural domain.
     */
    std::optional<std::array<glm::dvec2, 2>> bounds_{};
};

}

#endif
