/**
 * @file ray-pick.h
 * @brief Names the first topology entity encountered by a selection ray.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_RAY_PICK_H
#define TS_SOLID_QUERY_RAY_PICK_H

#include "face-hit.h"

#include <optional>
#include <utility>

namespace XOS::TS::Solid {

/**
 * @brief Ray origin and direction in model coordinates.
 */
using PickRay = std::pair<glm::dvec3, glm::dvec3>;

/**
 * @brief A failed or incomplete ray is distinct from a proven miss.
 */
enum class PickStatus {
    INVALID,
    UNRESOLVED,
    MISS,
    HIT
};

/**
 * @brief A selection result naming the supporting face and the specific incident entity.
 */
struct RayPick {
    /**
     * @brief Outcome for this input ray.
     */
    PickStatus status_ = PickStatus::INVALID;

    /**
     * @brief First meeting and outward normal, populated only for a hit.
     */
    FaceHit    hit_{};
    glm::dvec3 normal_{};

    /**
     * @brief Index of the vertex or edge if the meeting is on its tolerance band.
     */
    std::optional<std::size_t> edge_, vertex_;
};

}

#endif
