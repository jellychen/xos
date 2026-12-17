/**
 * @file selected-vertex.h
 * @brief Selected vertex used by op drift.
 */

#ifndef TS_SURFACE_OPERATOR_EDGE_SELECTED_VERTEX_H
#define TS_SURFACE_OPERATOR_EDGE_SELECTED_VERTEX_H

#include "op.h"

namespace XOS::TS::Surface::EdgeOps::Detail {

/**
 * @brief Selected vertex for edge editing.
 */
struct SelectedVertex {
    /**
     * @brief Neighbors.
     */
    std::array<Vertex, 2U> neighbors_{};

    /**
     * @brief Edges in storage order.
     */
    std::array<Edge, 2U> edges_{};

    /**
     * @brief Degree.
     */
    std::uint8_t degree_ = 0U;
};
}

#endif
