/**
 * @file vertex-info.h
 * @brief Vertex info used by patch builder.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_E_VERTEX_INFO_H
#define TS_SURFACE_OPERATOR_CHAMFER_E_VERTEX_INFO_H

#include "patch-builder.h"
#include "vertex-inset.h"
#include "topology-snapshot.h"

namespace XOS::TS::Surface::Chamfer::E::Detail {

/**
 * @brief Vertex info for chamfer editing.
 */
struct VertexInfo {
    /**
     * @brief Vertex associated with this record.
     */
    Vertex vertex_;

    /**
     * @brief Selected edges in storage order.
     */
    std::vector<Edge> selected_edges_;
};
}

#endif
