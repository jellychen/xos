/**
 * @file vertex.h
 * @brief Sweep geometry for vertex.
 */

/*
 * Copyright 2015 Google Inc.
 * Adapted from the Ganesh triangulators in Skia m144 under the BSD license in LICENSE.
 */

#ifndef XOS_PICASSO_XPU_CORE_VERTEX_H
#define XOS_PICASSO_XPU_CORE_VERTEX_H

#include "triangulator.h"

namespace XOS::Picasso::Xpu::Detail::Mesh {

struct SkeletonVertex;

/**
 * @brief Device point with incident edges ordered on each side of the sweep.
 */
struct Triangulator::Vertex {
    /**
     * @brief Initialize device point with incident edges ordered on each side of the sweep.
     * @param point Intersection position in device pixels.
     * @param alpha Coverage in the range zero to 255.
     */
    Vertex(const FloatPoint& point, std::uint8_t alpha)
        : point_(point),
          prev_(nullptr),
          next_(nullptr),
          first_edge_above_(nullptr),
          last_edge_above_(nullptr),
          first_edge_below_(nullptr),
          last_edge_below_(nullptr),
          left_enclosing_edge_(nullptr),
          right_enclosing_edge_(nullptr),
          partner_(nullptr),
          alpha_(alpha),
          synthetic_(false) {
    }

    /**
     * @brief Position in device pixels.
     */
    FloatPoint point_;

    /**
     * @brief Predecessor in traversal order or null at the start of an open chain.
     */
    Vertex* prev_;

    /**
     * @brief Successor in traversal order or null at the end of an open chain.
     */
    Vertex* next_;

    /**
     * @brief First segment in the fan above the vertex.
     */
    Edge* first_edge_above_;

    /**
     * @brief Last segment in the fan above the vertex.
     */
    Edge* last_edge_above_;

    /**
     * @brief First segment in the fan below the vertex.
     */
    Edge* first_edge_below_;

    /**
     * @brief Last segment in the fan below the vertex.
     */
    Edge* last_edge_below_;

    /**
     * @brief Nearest active segment on the left.
     */
    Edge* left_enclosing_edge_;

    /**
     * @brief Nearest active segment on the right.
     */
    Edge* right_enclosing_edge_;

    /**
     * @brief Corresponding node across a split or coverage transition.
     */
    Vertex* partner_;

    /**
     * @brief Arena-owned collapse node, initialized on arrival at this vertex in the offset pass.
     */
    SkeletonVertex* skeleton_ = nullptr;

    /**
     * @brief Vertex coverage from zero to 255.
     */
    std::uint8_t alpha_;

    /**
     * @brief True for an auxiliary vertex introduced during mesh repair.
     */
    bool synthetic_;

    /**
     * @brief Test whether any incident segment remains.
     * @return True when any incident segment remains.
     */
    bool IsConnected() const {
        return this->first_edge_above_ || this->first_edge_below_;
    }
};

}

#endif
