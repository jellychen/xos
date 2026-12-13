/**
 * @file cubic.h
 * @brief Evaluate cubic Bézier curves and isolate their critical parameters.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_CUBIC_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_CUBIC_H

#include "../intersection/parameter-curve.h"
#include "../storage.h"
#include "cubic-base.h"
#include "point.h"

namespace XOS::Picasso::Detail::Boolean {

class Intersections;
class GraphGlobalState;
struct DConic;
struct DCubicPair;
struct DLine;
struct DQuad;
struct DoubleRect;

/*
 * Given the set [0, 1, 2, 3], and two of the four members, compute an XOR mask
 *    that computes the other two. Note that:
 *
 *    one ^ two == 3 for (0, 3), (1, 2)
 *    one ^ two <  3 for (0, 1), (0, 2), (1, 3), (2, 3)
 *    3 - (one ^ two) is either 0, 1, or 2
 *    1 >> (3 - (one ^ two)) is either 0 or 1
 * thus:
 *    returned == 2 for (0, 3), (1, 2)
 *    returned == 3 for (0, 1), (0, 2), (1, 3), (2, 3)
 * given that:
 *    (0, 3) ^ 2 -> (2, 1)  (1, 2) ^ 2 -> (3, 0)
 *    (0, 1) ^ 3 -> (3, 2)  (0, 2) ^ 3 -> (3, 1)  (1, 3) ^ 3 -> (2, 0)  (2, 3) ^ 3 -> (1, 0)
 */

/**
 * @brief Identify the remaining pair after excluding one control.
 * @param one First scalar operand.
 * @param two Second scalar operand.
 * @return Remaining control indices.
 */
inline int OtherTwo(int one, int two) {
    return 1 >> (3 - (one ^ two)) ^ 3;
}

/**
 * @brief Adjacent cubic pieces sharing the split point.
 */
struct DCubicPair {
    /**
     * @brief Read the first element in traversal order.
     * @return First element in traversal order.
     */
    DCubic First() const {
        return (const DCubic&)pts_[0];
    }

    /**
     * @brief Access the second element in traversal order.
     * @return Second member of the pair.
     */
    DCubic Second() const {
        return (const DCubic&)pts_[3];
    }

    /**
     * @brief Controls in increasing parameter order.
     */
    DoublePoint pts_[7];
};

/**
 * @brief Adapts cubic controls to the common subdivision interface.
 */
class TCubic : public TCurve {
public:

    /**
     * @brief Polynomial cubic controls.
     */
    DCubic cubic_;

    /**
     * @brief Prepare cubic controls for interval subdivision.
     */
    TCubic() {
    }

    /**
     * @brief Prepare cubic controls for interval subdivision.
     * @param c Control geometry in path coordinates.
     */
    TCubic(const DCubic& c) : cubic_(c) {
    }

    /**
     * @brief Access an indexed component of the stored geometry.
     * @param n Zero-based component index.
     * @return The indexed component, borrowed for reference results.
     */
    const DoublePoint& operator[](int n) const override {
        return cubic_[n];
    }

    /**
     * @brief Access an indexed component of the stored geometry.
     * @param n Zero-based component index.
     * @return The indexed component, borrowed for reference results.
     */
    DoublePoint& operator[](int n) override {
        return cubic_[n];
    }

    /**
     * @brief Detect a fragment whose controls have coalesced.
     * @return True when the fragment has no remaining geometric extent.
     */
    bool CheckCollapse() const override {
        return cubic_.CheckCollapse();
    }

    /**
     * @brief Test whether interior controls project between the endpoints.
     * @return True when the interior controls lie between the endpoint projections.
     */
    bool ControlsInside() const override {
        return cubic_.ControlsInside();
    }

    /**
     * @brief Evaluate the tangent in increasing parameter order.
     * @param t Normalized curve parameter.
     * @return Direction in path units.
     */
    DoubleVector DxdyAtT(double t) const override {
        return cubic_.DxdyAtT(t);
    }

    /**
     * @brief Reject disjoint convex hulls before refining the parameter intervals.
     * @param quad Quadratic controls in path order.
     * @param isLinear Receives whether the control hull is effectively a line.
     * @return True when further intersection testing is necessary.
     */
    bool HullIntersects(const DQuad& quad, bool* isLinear) const override;

    /**
     * @brief Reject disjoint convex hulls before refining the parameter intervals.
     * @param conic Rational quadratic controls and weight.
     * @param isLinear Receives whether the control hull is effectively a line.
     * @return True when further intersection testing is necessary.
     */
    bool HullIntersects(const DConic& conic, bool* isLinear) const override;

    /**
     * @brief Reject disjoint convex hulls before refining the parameter intervals.
     * @param cubic Cubic controls in path order.
     * @param isLinear Receives whether the control hull is effectively a line.
     * @return True when further intersection testing is necessary.
     */
    bool HullIntersects(const DCubic& cubic, bool* isLinear) const override {
        return cubic.HullIntersects(cubic_, isLinear);
    }

    /**
     * @brief Reject disjoint convex hulls before refining the parameter intervals.
     * @param curve Curve participating in the current calculation.
     * @param isLinear Receives whether the control hull is effectively a line.
     * @return True when further intersection testing is necessary.
     */
    bool HullIntersects(const TCurve& curve, bool* isLinear) const override {
        return curve.HullIntersects(cubic_, isLinear);
    }

    /**
     * @brief Solve for contacts between this curve and a directed line.
     * @param i Receives positions and matching curve parameters.
     * @param line Directed line used for projection or intersection.
     * @return Number of accepted contacts.
     */
    int IntersectRay(Intersections* i, const DLine& line) const override;

    /**
     * @brief Identify the rational quadratic representation.
     * @return True when the active curve is rational quadratic.
     */
    bool IsConic() const override {
        return false;
    }

    /**
     * @brief Allocate a matching concrete curve for subdivision.
     * @param heap Arena for interval and contact records.
     * @return Borrowed storage valid until the owning arena is destroyed.
     */
    TCurve* Make(Arena& heap) const override {
        return heap.Make<TCubic>();
    }

    /**
     * @brief Bound the number of isolated contacts supported by the curve.
     * @return Number of accepted contacts.
     */
    int MaxIntersections() const override {
        return DCubic::max_intersections_;
    }

    /**
     * @brief Select the two controls opposite a chosen triangle vertex.
     * @param oddMan Index of the control to exclude.
     * @param endPt Receives the two remaining controls.
     */
    void OtherPts(int oddMan, const DoublePoint* endPt[2]) const override {
        cubic_.OtherPts(oddMan, endPt);
    }

    /**
     * @brief Count the controls including both endpoints.
     * @return Number of controls including both endpoints.
     */
    int PointCount() const override {
        return DCubic::point_count_;
    }

    /**
     * @brief Locate the final control in the current curve representation.
     * @return Last control index.
     */
    int PointLast() const override {
        return DCubic::point_last_;
    }

    /**
     * @brief Evaluate the curve at a normalized parameter.
     * @param t Normalized curve parameter.
     * @return Position in path coordinates.
     */
    DoublePoint PtAtT(double t) const override {
        return cubic_.PtAtT(t);
    }

    /**
     * @brief Compute an enclosure from the supplied geometry.
     * @param rect Rectangle in path coordinates.
     */
    void SetBounds(DoubleRect* rect) const override;

    /**
     * @brief Restrict the Bézier controls to the requested parameter interval.
     * @param t1 First curve parameter.
     * @param t2 Second curve parameter.
     * @param curve Curve participating in the current calculation.
     */
    void SubDivide(double t1, double t2, TCurve* curve) const override {
        ((TCubic*)curve)->cubic_ = cubic_.SubDivide(t1, t2);
    }
};

}

#endif
