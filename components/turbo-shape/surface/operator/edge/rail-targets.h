/**
 * @file rail-targets.h
 * @brief Rail targets used by op drift.
 */

#ifndef TS_SURFACE_OPERATOR_EDGE_RAIL_TARGETS_H
#define TS_SURFACE_OPERATOR_EDGE_RAIL_TARGETS_H

#include "op.h"

namespace XOS::TS::Surface::EdgeOps::Detail {

/**
 * @brief Rail targets for edge editing.
 */
struct RailTargets {
    /**
     * @brief Initial position or range boundary.
     */
    std::array<glm::vec3, 2U> start_{};

    /**
     * @brief Past-the-end position.
     */
    std::array<glm::vec3, 2U> end_{};
};
}

#endif
