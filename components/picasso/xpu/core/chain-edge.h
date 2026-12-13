/**
 * @file chain-edge.h
 * @brief Directed segments retained during polygon emission.
 */

/*
 * Copyright 2015 Google Inc.
 * Adapted from the Ganesh triangulators in Skia m144 under the BSD license in LICENSE.
 */

#ifndef XOS_PICASSO_XPU_CORE_CHAIN_EDGE_H
#define XOS_PICASSO_XPU_CORE_CHAIN_EDGE_H

#include "triangulator.h"

namespace XOS::Picasso::Xpu::Detail::Mesh {

/**
 * @brief Connect two vertices along one or both monotone chains.
 * @details A polygon diagonal is created after intersection processing. It needs
 * no line equation, active neighbors, angular fans or references to adjacent regions.
 */
struct Triangulator::ChainEdge {
    /**
     * @brief Initialize a segment before either face consumes it.
     * @param top Earlier endpoint.
     * @param bottom Later endpoint.
     * @param winding Signed crossing count.
     * @param type Role of the segment in the mesh.
     */
    ChainEdge(Vertex* top, Vertex* bottom, int winding, EdgeType type)
        : top_(top),
          bottom_(bottom),
          left_poly_next_(nullptr),
          right_poly_next_(nullptr),
          winding_(winding),
          type_(type),
          used_in_left_poly_(false),
          used_in_right_poly_(false) {
    }

    /**
     * @brief Earlier endpoint in sweep order.
     */
    Vertex* top_;

    /**
     * @brief Later endpoint in sweep order.
     */
    Vertex* bottom_;

    /**
     * @brief Successor on the left polygon chain.
     */
    ChainEdge* left_poly_next_;

    /**
     * @brief Successor on the right polygon chain.
     */
    ChainEdge* right_poly_next_;

    /**
     * @brief Signed winding contribution in sweep order.
     */
    int winding_;

    /**
     * @brief Classification used when connecting coverage boundaries.
     */
    EdgeType type_;

    /**
     * @brief Whether the left region already consumed this segment.
     */
    bool used_in_left_poly_;

    /**
     * @brief Whether the right region already consumed this segment.
     */
    bool used_in_right_poly_;
};

}

#endif
