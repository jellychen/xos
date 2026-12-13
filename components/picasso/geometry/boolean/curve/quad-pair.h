/**
 * @file quad-pair.h
 * @brief Two quadratic arcs sharing a subdivision point.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_QUAD_PAIR_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_QUAD_PAIR_H

#include "point.h"

namespace XOS::Picasso::Detail::Boolean {

struct DQuad;

/**
 * @brief Adjacent quadratic pieces sharing the split point.
 */
struct DQuadPair {
    /**
     * @brief Read the first element in traversal order.
     * @return Borrowed first element in traversal order within this operation.
     */
    const DQuad& First() const {
        return (const DQuad&)pts_[0];
    }

    /**
     * @brief Access the second element in traversal order.
     * @return Borrowed dquad within the current operation.
     */
    const DQuad& Second() const {
        return (const DQuad&)pts_[2];
    }

    /**
     * @brief Controls in increasing parameter order.
     */
    DoublePoint pts_[5];
};

}

#endif
