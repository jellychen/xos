/**
 * @file curve-edge.h
 * @brief Provides the exact curve of a shared solid edge in increasing parameter order.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_CURVE_EDGE_H
#define TS_SOLID_TOPO_CURVE_EDGE_H

#include "solid/curve/curve.h"

#include <cstdint>
#include <glm/vec2.hpp>

namespace XOS::TS::Solid {

/**
 * @brief One optional nonlinear edge definition shared by its two incident faces.
 * @details Unspecified edges are straight. Both incident faces reference the same two vertices.
 */
struct CurveEdge {
    /**
     * @brief Start and end vertex IDs at the ends of the curve's native domain.
     */
    glm::uvec2 vertices_;

    /**
     * @brief Complete bounded spatial curve, including both endpoints.
     */
    Curve curve_;

    /**
     * @brief Nonzero identity from TrimmedFace::edge_ids_, or zero for endpoint pairing.
     */
    std::uint32_t id_ = 0;
};

}

#endif
