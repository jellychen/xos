/**
 * @file edge-pick.h
 * @brief Picks physical edges on exact curves and straight segments.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_EDGE_PICK_H
#define TS_SOLID_TOPO_EDGE_PICK_H

#include "body.h"

namespace XOS::TS::Solid {

/**
 * @brief A selectable edge of a single immutable snapshot.
 */
struct EdgePick {
    /**
     * @brief Source edge index.
     */
    std::size_t edge_;
    /**
     * @brief World position on the bounded curve.
     */
    glm::dvec3 point_;
    /**
     * @brief Normalized increasing parameter for Boundary::EdgePoint and unsigned distance.
     */
    double fraction_, distance_;
};

/**
 * @brief Projects a point onto one complete bounded edge.
 * @param body Source snapshot.
 * @param edge Edge in the current boundary.
 * @param target Finite query in model coordinates.
 * @return Closest hit or no value on a missing edge or failed projection.
 */
[[nodiscard]] std::optional<EdgePick>
ClosestEdgePoint(const Body& body, std::size_t edge, glm::dvec3 target);

/**
 * @brief Selects the nearest physical edge, excluding chart seams of native full turns.
 * @param body Source snapshot.
 * @param target Finite query in model coordinates.
 * @return Nearest hit in shell order or no value on a missing or unresolved boundary.
 */
[[nodiscard]] std::optional<EdgePick> NearestEdge(const Body& body, glm::dvec3 target);

}

#endif
