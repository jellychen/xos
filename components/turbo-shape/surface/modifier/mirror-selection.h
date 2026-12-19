/**
 * @file mirror-selection.h
 * @brief Control handles and their reflected counterparts for one joint edit.
 */

#ifndef TS_SURFACE_MODIFIER_MIRROR_SELECTION_H
#define TS_SURFACE_MODIFIER_MIRROR_SELECTION_H

#include "surface/mesh.h"

#include <vector>

namespace XOS::TS::Surface {

/**
 * @brief Keeps control elements first. Each reflected handle appears at most once.
 */
struct MirrorSelection {
    /**
     * @brief Control points or their expanded selection.
     */
    std::vector<Vertex> vertices_;

    /**
     * @brief Undirected edges, including any shared seam only once.
     */
    std::vector<Edge> edges_;

    /**
     * @brief Polygon handles on the control or on the evaluated surface.
     */
    std::vector<Face> faces_;
};

}

#endif
