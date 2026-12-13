/**
 * @file monotone-poly.h
 * @brief Sweep geometry for monotone poly.
 */

/*
 * Copyright 2015 Google Inc.
 * Adapted from the Ganesh triangulators in Skia m144 under the BSD license in LICENSE.
 */

#ifndef XOS_PICASSO_XPU_CORE_MONOTONE_POLY_H
#define XOS_PICASSO_XPU_CORE_MONOTONE_POLY_H

#include "edge.h"

namespace XOS::Picasso::Xpu::Detail::Mesh {

/**
 * @brief One monotone chain in a winding region.
 */
struct Triangulator::MonotonePolygon {
    /**
     * @brief Initialize one monotone chain in a winding region.
     * @param edge Segment being processed.
     * @param side Polygon chain selected by the sweep.
     * @param winding Signed crossing count.
     */
    MonotonePolygon(ChainEdge* edge, Side side, int winding)
        : first_edge_(edge), last_edge_(edge), next_(nullptr), side_(side), winding_(winding) {
        if (side == Side::RIGHT) {
            edge->used_in_right_poly_ = true;
        } else {
            edge->used_in_left_poly_ = true;
        }
    }

    /**
     * @brief Initial edge of the chain.
     */
    ChainEdge* first_edge_;

    /**
     * @brief Terminal edge of the chain.
     */
    ChainEdge* last_edge_;

    /**
     * @brief Successor in traversal order or null at the end of an open chain.
     */
    MonotonePolygon* next_;

    /**
     * @brief Side of the winding region traced by this chain.
     */
    Side side_;

    /**
     * @brief Signed winding contribution in sweep order.
     */
    int winding_;

    /**
     * @brief Extend a monotone chain or begin a partner region at a split.
     * @param edge Segment being processed.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    void AddEdge(ChainEdge* edge);
};

}

#endif
