/**
 * @file skeleton-vertex.h
 * @brief Straight skeleton vertex at an advancing coverage front.
 */

/*
 * Copyright 2020 Google Inc.
 * Adapted from the Ganesh triangulators in Skia m144 under the BSD license in LICENSE.
 */

#ifndef XOS_PICASSO_XPU_CORE_SKELETON_VERTEX_H
#define XOS_PICASSO_XPU_CORE_SKELETON_VERTEX_H

#include "feather-triangulator.h"

namespace XOS::Picasso::Xpu::Detail::Mesh {

using Vertex       = Triangulator::Vertex;
using SkeletonEdge = FeatherTriangulator::SkeletonEdge;

/**
 * @brief Link in a temporary chain of surviving skeleton vertices.
 */
struct SkeletonVertex {
    /**
     * @brief Initialize link in a temporary chain of surviving skeleton vertices.
     * @param v Vertex at the current sweep position.
     */
    SkeletonVertex(Vertex* v) : vertex_(v), prev_(nullptr), next_(nullptr) {
    }

    /**
     * @brief Borrowed mesh vertex on the collapse chain.
     */
    Vertex* vertex_;

    /**
     * @brief Predecessor in traversal order or null at the start of an open chain.
     */
    SkeletonEdge* prev_;

    /**
     * @brief Successor in traversal order or null at the end of an open chain.
     */
    SkeletonEdge* next_;
};

}

#endif
