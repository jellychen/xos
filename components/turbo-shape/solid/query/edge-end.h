/**
 * @file edge-end.h
 * @brief Resolves the face implied by a pick at an extrusion boundary.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_EDGE_END_H
#define TS_SOLID_QUERY_EDGE_END_H

#include <cstddef>
#include <optional>

namespace XOS::TS::Solid {

/**
 * @brief Keep the original face, use one incident face, or keep the picked level.
 */
enum class EdgeEndKind {
    NOT_EDGE,
    FACE,
    BOTH
};

/**
 * @brief Decision for a valid extrusion end query.
 */
struct EdgeEnd {
    /**
     * @brief How to interpret the pick.
     */
    EdgeEndKind kind_ = EdgeEndKind::NOT_EDGE;

    /**
     * @brief Snapshot face number, present only for FACE.
     */
    std::optional<std::size_t> face_;
};

}

#endif
