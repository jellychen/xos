/**
 * @file edge-record.h
 * @brief Edge record used by patch builder.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_E_EDGE_RECORD_H
#define TS_SURFACE_OPERATOR_CHAMFER_E_EDGE_RECORD_H

#include "patch-builder.h"
#include "vertex-inset.h"
#include "topology-snapshot.h"

namespace XOS::TS::Surface::Chamfer::E::Detail {

/**
 * @brief Edge record for chamfer editing.
 */
struct EdgeRecord {
    /**
     * @brief Edge associated with this record.
     */
    Edge edge_;

    /**
     * @brief Component V1.
     */
    Vertex v1_;

    /**
     * @brief Component V2.
     */
    Vertex v2_;

    /**
     * @brief Polygon data in face order.
     */
    std::vector<Face> faces_;
};
}

#endif
