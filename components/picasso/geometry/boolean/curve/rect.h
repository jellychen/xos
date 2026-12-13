/**
 * @file rect.h
 * @brief Axis-aligned enclosures of double-precision control polygons.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_RECT_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_RECT_H

#include "../storage.h"
#include "arithmetic.h"
#include "point.h"

namespace XOS::Picasso::Detail::Boolean {

class TCurve;
struct DConic;
struct DCubic;
struct DQuad;

/**
 * @brief Axis-aligned enclosure for double-precision curve fragments.
 */
struct DoubleRect {
    /**
     * @brief Maximum vertical coordinate in path units. Minimum horizontal coordinate in
     *     path units. Maximum horizontal coordinate in path units. Minimum vertical
     *     coordinate in path units.
     */
    double left_, top_, right_, bottom_;

    /**
     * @brief Incorporate a new contribution into the current arrangement.
     * @param pt Candidate position in path coordinates.
     */
    void Add(const DoublePoint& pt) {
        left_   = std::min(left_, pt.x_);
        top_    = std::min(top_, pt.y_);
        right_  = std::max(right_, pt.x_);
        bottom_ = std::max(bottom_, pt.y_);
    }

    /**
     * @brief Check whether the candidate is inside the represented range.
     * @param pt Candidate position in path coordinates.
     * @return True when the supplied value lies in the represented range.
     */
    bool Contains(const DoublePoint& pt) const {
        return ApproximatelyBetween(left_, pt.x_, right_) &&
               ApproximatelyBetween(top_, pt.y_, bottom_);
    }

    /**
     * @brief Test for a nonempty overlap before further refinement.
     * @param r Bounds of the other region.
     * @return True when the ranges overlap.
     */
    bool Intersects(const DoubleRect& r) const {
        return r.left_ <= right_ && left_ <= r.right_ && r.top_ <= bottom_ && top_ <= r.bottom_;
    }

    /**
     * @brief Replace the stored geometry with the supplied components.
     * @param pt Candidate position in path coordinates.
     */
    void Set(const DoublePoint& pt) {
        left_ = right_ = pt.x_;
        top_ = bottom_ = pt.y_;
    }

    /**
     * @brief Measure horizontal extent in path units.
     * @return Signed horizontal extent in path units.
     */
    double Width() const {
        return right_ - left_;
    }

    /**
     * @brief Measure vertical extent in path units.
     * @return Signed vertical extent in path units.
     */
    double Height() const {
        return bottom_ - top_;
    }

    /**
     * @brief Compute an enclosure from the supplied geometry.
     * @param curve Curve participating in the current calculation.
     */
    void SetBounds(const DConic& curve) {
        SetBounds(curve, curve, 0, 1);
    }

    /**
     * @brief Compute an enclosure from the supplied geometry.
     * @param curve Curve participating in the current calculation.
     * @param sub Restricted portion of the curve.
     * @param startT Initial parameter along the source curve.
     * @param endT Terminal parameter along the source curve.
     */
    void SetBounds(const DConic& curve, const DConic& sub, double startT, double endT);

    /**
     * @brief Compute an enclosure from the supplied geometry.
     * @param curve Curve participating in the current calculation.
     */
    void SetBounds(const DCubic& curve) {
        SetBounds(curve, curve, 0, 1);
    }

    /**
     * @brief Compute an enclosure from the supplied geometry.
     * @param curve Curve participating in the current calculation.
     * @param sub Restricted portion of the curve.
     * @param startT Initial parameter along the source curve.
     * @param endT Terminal parameter along the source curve.
     */
    void SetBounds(const DCubic& curve, const DCubic& sub, double startT, double endT);

    /**
     * @brief Compute an enclosure from the supplied geometry.
     * @param curve Curve participating in the current calculation.
     */
    void SetBounds(const DQuad& curve) {
        SetBounds(curve, curve, 0, 1);
    }

    /**
     * @brief Compute an enclosure from the supplied geometry.
     * @param curve Curve participating in the current calculation.
     * @param sub Restricted portion of the curve.
     * @param startT Initial parameter along the source curve.
     * @param endT Terminal parameter along the source curve.
     */
    void SetBounds(const DQuad& curve, const DQuad& sub, double startT, double endT);

    /**
     * @brief Compute an enclosure from the supplied geometry.
     * @param curve Curve participating in the current calculation.
     */
    void SetBounds(const TCurve& curve);

    /**
     * @brief Check whether the candidate meets the representation constraints.
     * @return True when the candidate can participate in refinement.
     */
    bool Valid() const {
        return left_ <= right_ && top_ <= bottom_;
    }
};

}

#endif
