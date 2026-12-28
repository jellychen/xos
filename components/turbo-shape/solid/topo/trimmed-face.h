/**
 * @file trimmed-face.h
 * @brief Describes an outward face on a native plane or a bounded tensor patch.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_TRIMMED_FACE_H
#define TS_SOLID_TOPO_TRIMMED_FACE_H

#include "solid/surface/surface.h"

#include <cstdint>
#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief A support and outward-oriented rings of shared vertex IDs for Body::FromPatches.
 * @details The exterior runs counterclockwise viewed from outside. Tensor patches use
 * their four natural sides, omitting the side of a collapsed pole. Adjacent edges
 * may partition a side at exact surface vertices. Supply a CurveEdge for each
 * nonlinear interval in its own increasing parameter direction. Planes may have holes.
 * A linear axial support accepts two circular rims and two height-monotone
 * spatial curves. Its periodic seam is chosen from the unoccupied longitudes.
 */
struct TrimmedFace {
    /**
     * @brief Native support and whether its positive normal points into the material.
     */
    Surface surface_;
    bool    reversed_ = false;

    /**
     * @brief Outer vertex cycle and optional holes without repeated closing vertices.
     */
    std::vector<std::uint32_t>              outer_;
    std::vector<std::vector<std::uint32_t>> holes_;

    /**
     * @brief Optional outgoing edge identities in outer then hole order, one per corner.
     * A nonzero ID pairs exactly two opposite uses even when other edges have the same
     * endpoints. Omit the array or use zero to infer an edge from the endpoint pair.
     */
    std::vector<std::uint32_t> edge_ids_{};

    /**
     * @brief Declared exchange uncertainty in millimeters, zero when unspecified.
     * It never relaxes the numerical acceptance criteria of a trim.
     */
    double uncertainty_ = 0.;
};

}

#endif
