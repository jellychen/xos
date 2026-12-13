/**
 * @file graph-curve.h
 * @brief Single-precision controls transferred to the contour graph.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_GRAPH_CURVE_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_GRAPH_CURVE_H

#include "conic.h"
#include "cubic.h"
#include "quad.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Stores the controls selected by the owning segment verb.
 */
struct GraphCurve {
    /**
     * @brief Controls in increasing parameter order.
     */
    FloatPoint pts_[4];

    /**
     * @brief Rational weight used only for conic segments.
     */
    Scalar weight_;

    /**
     * @brief Access an indexed component of the stored geometry.
     * @param n Zero-based component index.
     * @return The indexed component, borrowed for reference results.
     */
    const FloatPoint& operator[](int n) const {
        return pts_[n];
    }

    /**
     * @brief Replace the stored geometry with the supplied components.
     * @param quad Quadratic controls in path order.
     */
    void Set(const DQuad& quad) {
        for (int index = 0; index < DQuad::point_count_; ++index) {
            pts_[index] = quad[index].AsFloatPoint();
        }
    }

    /**
     * @brief Replace the stored geometry with the supplied components.
     * @param cubic Cubic controls in path order.
     */
    void Set(const DCubic& cubic) {
        for (int index = 0; index < DCubic::point_count_; ++index) {
            pts_[index] = cubic[index].AsFloatPoint();
        }
    }
};

}

#endif
