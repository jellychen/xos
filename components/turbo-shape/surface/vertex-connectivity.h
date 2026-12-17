/**
 * @file vertex-connectivity.h
 * @brief Connectivity record stored in the vertex property pages.
 */

#ifndef TS_SURFACE_VERTEX_CONNECTIVITY_H
#define TS_SURFACE_VERTEX_CONNECTIVITY_H

#include "mesh-property.h"

namespace XOS::TS::Surface {

namespace Detail {

/**
 * @brief Vertex connectivity for halfedge connectivity.
 */
struct VertexConnectivity {
    /**
     * @brief Directed edge associated with this record.
     */
    Halfedge halfedge_;

    /**
     * @brief Tests the two values for equality.
     * @return True if the compared values are equal.
     */
    bool operator==(const VertexConnectivity&) const = default;
};
}

}

#endif
