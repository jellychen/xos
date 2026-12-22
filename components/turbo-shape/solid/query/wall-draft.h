/**
 * @file wall-draft.h
 * @brief Signed wall draft for planar face selections.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_WALL_DRAFT_H
#define TS_SOLID_QUERY_WALL_DRAFT_H

#include "face-surface.h"

namespace XOS::TS::Solid {

/**
 * @brief A shared draft angle or a set of incompatible walls.
 */
struct WallDraft {
    /**
     * @brief True if all adjacent walls have the same draft.
     */
    bool uniform_ = false;

    /**
     * @brief Signed angle in radians when uniform.
     */
    double radians_ = 0.;
};

/**
 * @brief Measures common wall draft relative to a planar face.
 * @param body Original solid.
 * @param face Index of the reference face.
 * @return Draft result or no value for a missing or nonplanar reference.
 */
[[nodiscard]] std::optional<WallDraft> WallsDraftTo(const Body& body, std::size_t face);

}

#endif
