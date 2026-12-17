/**
 * @file halfedge-connectivity.h
 * @brief Connectivity record stored in the halfedge property pages.
 */

#ifndef TS_SURFACE_HALFEDGE_CONNECTIVITY_H
#define TS_SURFACE_HALFEDGE_CONNECTIVITY_H

#include "mesh-property.h"

namespace XOS::TS::Surface {

namespace Detail {

/**
 * @brief Halfedge connectivity for halfedge connectivity.
 */
struct HalfedgeConnectivity {
    /**
     * @brief Face associated with this record.
     */
    Face face_;

    /**
     * @brief Vertex associated with this record.
     */
    Vertex vertex_;

    /**
     * @brief Next halfedge.
     */
    Halfedge next_halfedge_;

    /**
     * @brief Prev halfedge.
     */
    Halfedge prev_halfedge_;

    /**
     * @brief Tests the two values for equality.
     * @return True if the compared values are equal.
     */
    bool operator==(const HalfedgeConnectivity&) const = default;
};
}

}

#endif
