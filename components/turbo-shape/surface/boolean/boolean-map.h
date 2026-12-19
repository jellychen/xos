/**
 * @file boolean-map.h
 * @brief Selectable provenance of a checked Boolean preview.
 */

#ifndef TS_SURFACE_BOOLEAN_BOOLEAN_MAP_H
#define TS_SURFACE_BOOLEAN_BOOLEAN_MAP_H

#include "boolean/face-origin.h"
#include "surface/edge.h"

#include <vector>

namespace XOS::TS::Surface {

/**
 * @brief References one output version and the input slots used to build it.
 */
struct BooleanMap {
    /**
     * @brief Source polygon per physical output face. Ignore deleted slots.
     */
    std::vector<BooleanOrigin> faces_;

    /**
     * @brief Edges between different operands, including coplanar joins.
     * Internal subdivisions of one source polygon never enter this selection.
     */
    std::vector<Edge> seams_;
};

}

#endif
