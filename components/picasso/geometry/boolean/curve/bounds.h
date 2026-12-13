/**
 * @file bounds.h
 * @brief Conservative enclosures for rejecting disjoint curve pairs.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_BOUNDS_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_BOUNDS_H

#include "../storage.h"
#include "rect.h"

namespace XOS::Picasso::Detail::Boolean {

/*
 * GraphBounds, unlike FloatRect, does not consider a line to be empty.
 */

/**
 * @brief Bounds for rejecting disjoint pairs before solving for contacts.
 */
struct GraphBounds : public FloatRect {
    /**
     * @brief Test for a nonempty overlap before further refinement.
     * @param a First scalar operand.
     * @param b Second scalar operand.
     * @return True when the ranges overlap.
     */
    static bool Intersects(const GraphBounds& a, const GraphBounds& b) {
        return AlmostLessOrEqualUlps(a.left_, b.right_) &&
               AlmostLessOrEqualUlps(b.left_, a.right_) &&
               AlmostLessOrEqualUlps(a.top_, b.bottom_) && AlmostLessOrEqualUlps(b.top_, a.bottom_);
    }

    /*
     * Note that Add(), unlike FloatRect::Join() or FloatRect::growToInclude()
     * does not treat the bounds of horizontal and vertical lines as
     * empty rectangles.
     */

    /**
     * @brief Incorporate a new contribution into the current arrangement.
     * @param left Lower horizontal limit in path units.
     * @param top Lower vertical limit in path units.
     * @param right Upper horizontal limit in path units.
     * @param bottom Upper vertical limit in path units.
     */
    void Add(Scalar left, Scalar top, Scalar right, Scalar bottom) {
        if (left < left_) {
            left_ = left;
        }
        if (top < top_) {
            top_ = top;
        }
        if (right > right_) {
            right_ = right;
        }
        if (bottom > bottom_) {
            bottom_ = bottom;
        }
    }

    /**
     * @brief Incorporate a new contribution into the current arrangement.
     * @param toAdd New entry to link to the chain.
     */
    void Add(const GraphBounds& toAdd) {
        Add(toAdd.left_, toAdd.top_, toAdd.right_, toAdd.bottom_);
    }

    /**
     * @brief Incorporate a new contribution into the current arrangement.
     * @param pt Candidate position in path coordinates.
     */
    void Add(const FloatPoint& pt) {
        if (pt.x_ < left_) {
            left_ = pt.x_;
        }
        if (pt.y_ < top_) {
            top_ = pt.y_;
        }
        if (pt.x_ > right_) {
            right_ = pt.x_;
        }
        if (pt.y_ > bottom_) {
            bottom_ = pt.y_;
        }
    }

    /**
     * @brief Incorporate a new contribution into the current arrangement.
     * @param pt Candidate position in path coordinates.
     */
    void Add(const DoublePoint& pt) {
        if (pt.x_ < left_) {
            left_ = DoubleToScalar(pt.x_);
        }
        if (pt.y_ < top_) {
            top_ = DoubleToScalar(pt.y_);
        }
        if (pt.x_ > right_) {
            right_ = DoubleToScalar(pt.x_);
        }
        if (pt.y_ > bottom_) {
            bottom_ = DoubleToScalar(pt.y_);
        }
    }

    /**
     * @brief Test containment with a floating-point margin on each side.
     * @param pt Candidate position in path coordinates.
     * @return Whether containment with a floating-point margin on each side holds.
     */
    bool AlmostContains(const FloatPoint& pt) const {
        return AlmostLessOrEqualUlps(left_, pt.x_) && AlmostLessOrEqualUlps(pt.x_, right_) &&
               AlmostLessOrEqualUlps(top_, pt.y_) && AlmostLessOrEqualUlps(pt.y_, bottom_);
    }

    /**
     * @brief Check whether the candidate is inside the represented range.
     * @param pt Candidate position in path coordinates.
     * @return True when the supplied value lies in the represented range.
     */
    bool Contains(const FloatPoint& pt) const {
        return left_ <= pt.x_ && top_ <= pt.y_ && right_ >= pt.x_ && bottom_ >= pt.y_;
    }

    using INHERITED = FloatRect;
};

}

#endif
