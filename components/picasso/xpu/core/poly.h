/**
 * @file poly.h
 * @brief Sweep geometry for poly.
 */

/*
 * Copyright 2015 Google Inc.
 * Adapted from the Ganesh triangulators in Skia m144 under the BSD license in LICENSE.
 */

#ifndef XOS_PICASSO_XPU_CORE_POLY_H
#define XOS_PICASSO_XPU_CORE_POLY_H

#include "monotone-poly.h"

namespace XOS::Picasso::Xpu::Detail::Mesh {

/**
 * @brief Winding region assembled from adjacent monotone chains.
 */
struct Triangulator::Poly {
    /**
     * @brief Initialize winding region assembled from adjacent monotone chains.
     * @param v Vertex at the current sweep position.
     * @param winding Signed crossing count.
     */
    Poly(Vertex* v, int winding);

    /**
     * @brief Extend a monotone chain or begin a partner region at a split.
     * @param e Segment being processed.
     * @param side Polygon chain selected by the sweep.
     * @param tri Sweep owning the graph arena.
     * @return Region to continue after the insertion.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    Poly* AddEdge(ChainEdge* e, Side side, Triangulator* tri);

    /**
     * @brief Locate the trailing endpoint of the chain.
     * @return Borrowed final endpoint.
     */
    Vertex* LastVertex() const {
        return tail_ ? tail_->last_edge_->bottom_ : first_vertex_;
    }

    /**
     * @brief Initial vertex of the winding region.
     */
    Vertex* first_vertex_;

    /**
     * @brief First linked node or null for an empty chain.
     */
    MonotonePolygon* head_;

    /**
     * @brief Last linked node or null for an empty chain.
     */
    MonotonePolygon* tail_;

    /**
     * @brief Successor in traversal order or null at the end of an open chain.
     */
    Poly* next_;

    /**
     * @brief Corresponding node across a split or coverage transition.
     */
    Poly* partner_;

    /**
     * @brief Signed winding contribution in sweep order.
     */
    int winding_;

    /**
     * @brief Vertex count used to bound triangle output.
     */
    int count_;
};

}

#endif
