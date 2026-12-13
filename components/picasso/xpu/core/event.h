/**
 * @file event.h
 * @brief Coverage collapse event.
 */

/*
 * Copyright 2020 Google Inc.
 * Adapted from the Ganesh triangulators in Skia m144 under the BSD license in LICENSE.
 */

#ifndef XOS_PICASSO_XPU_CORE_EVENT_H
#define XOS_PICASSO_XPU_CORE_EVENT_H

#include "feather-triangulator.h"

namespace XOS::Picasso::Xpu::Detail::Mesh {

/**
 * @brief Pending collapse of a skeleton segment at a particular coverage.
 */
struct FeatherTriangulator::Event {
    /**
     * @brief Initialize pending collapse of a skeleton segment at a particular coverage.
     * @param edge Segment being processed.
     * @param point Intersection position in device pixels.
     * @param alpha Coverage in the range zero to 255.
     */
    Event(SkeletonEdge* edge, const FloatPoint& point, std::uint8_t alpha)
        : edge_(edge), point_(point), alpha_(alpha) {
    }

    /**
     * @brief Borrowed segment associated with this collapse.
     */
    SkeletonEdge* edge_;

    /**
     * @brief Position in device pixels.
     */
    FloatPoint point_;

    /**
     * @brief Vertex coverage from zero to 255.
     */
    std::uint8_t alpha_;

    /**
     * @brief Resolve a collapse and reschedule affected neighboring segments.
     * @param mesh Vertex chain for the current pass.
     * @param c Lexicographic sweep order.
     * @param events Pending collapse queue.
     * @param triangulator Coverage pass owning the offset mesh.
     * @throws std::bad_alloc If scratch or output storage cannot grow.
     */
    void Apply(
        VertexList*          mesh,
        const Comparator&    c,
        EventList*           events,
        FeatherTriangulator* triangulator);
};

}

#endif
