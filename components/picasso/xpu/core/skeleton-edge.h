/**
 * @file skeleton-edge.h
 * @brief Directed skeleton segment with a pending collapse.
 */

/*
 * Copyright 2020 Google Inc.
 * Adapted from the Ganesh triangulators in Skia m144 under the BSD license in LICENSE.
 */

#ifndef XOS_PICASSO_XPU_CORE_SKELETON_EDGE_H
#define XOS_PICASSO_XPU_CORE_SKELETON_EDGE_H

#include "skeleton-vertex.h"
#include "event.h"

namespace XOS::Picasso::Xpu::Detail::Mesh {

/**
 * @brief Offset edge awaiting collapse or replacement.
 */
struct FeatherTriangulator::SkeletonEdge {
    /**
     * @brief Initialize an offset edge awaiting collapse or replacement.
     * @param edge Segment being processed.
     * @param prev Preceding node in traversal order.
     * @param next Following node in traversal order.
     */
    SkeletonEdge(Edge* edge, SkeletonVertex* prev, SkeletonVertex* next)
        : edge_(edge), event_(nullptr), prev_(prev), next_(next) {
    }

    /**
     * @brief Borrowed segment associated with this collapse.
     */
    Edge* edge_;

    /**
     * @brief Pending collapse or null if this segment has no scheduled event.
     */
    Event* event_;

    /**
     * @brief Predecessor in traversal order or null at the start of an open chain.
     */
    SkeletonVertex* prev_;

    /**
     * @brief Successor in traversal order or null at the end of an open chain.
     */
    SkeletonVertex* next_;

    /**
     * @brief Next segment in construction order, independent of topology edits during collapse.
     */
    SkeletonEdge* pending_next_ = nullptr;
};

}

#endif
