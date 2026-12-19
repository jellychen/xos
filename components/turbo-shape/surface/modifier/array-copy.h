/**
 * @file array-copy.h
 * @brief Control element correspondence for one member of a mesh array.
 */

#ifndef TS_SURFACE_MODIFIER_ARRAY_COPY_H
#define TS_SURFACE_MODIFIER_ARRAY_COPY_H

#include "surface/mesh.h"

#include <vector>

namespace XOS::TS::Surface {

/**
 * @brief Index each column by the original handle. Deleted slots remain invalid.
 * @details An occupied halfedge maps to the same incoming corner even if its
 * opposite side belongs to another copy. Query its edge for edge selections.
 */
struct ArrayCopy {
    /**
     * @brief Output vertices, including shared handles at welded boundaries.
     */
    std::vector<Vertex> vertices_;

    /**
     * @brief Directed edge and polygon correspondences in the accepted result.
     */
    std::vector<Halfedge> halfedges_;
    std::vector<Face>     faces_;
};

/**
 * @brief Entry zero represents the original. Other entries follow transform order.
 */
using ArrayMap = std::vector<ArrayCopy>;

}

#endif
