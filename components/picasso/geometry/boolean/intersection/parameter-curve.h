/**
 * @file parameter-curve.h
 * @brief Provide common subdivision operations for curves of different degrees.
 */

/*
 * Copyright 2018 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_INTERSECTION_PARAMETER_CURVE_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_INTERSECTION_PARAMETER_CURVE_H

#include "../curve/point.h"
#include "../storage.h"

namespace XOS::Picasso::Detail::Boolean {

class Arena;
class Intersections;
struct DoubleRect;
struct DLine;
struct DQuad;
struct DCubic;
struct DConic;

/**
 * @brief Subdivision interface for polynomial and rational curve fragments owned by an arena.
 */
class TCurve {
public:

    /**
     * @brief End the lifetime of a curve view without releasing arena storage.
     */
    ~TCurve() = default;

    /**
     * @brief Access an indexed component of the stored geometry.
     * @param n Zero-based component index.
     * @return The indexed component, borrowed for reference results.
     */
    virtual const DoublePoint& operator[](int n) const = 0;

    /**
     * @brief Access an indexed component of the stored geometry.
     * @param n Zero-based component index.
     * @return The indexed component, borrowed for reference results.
     */
    virtual DoublePoint& operator[](int n) = 0;

    /**
     * @brief Detect a fragment whose controls have coalesced.
     * @return True when the fragment has no remaining geometric extent.
     */
    virtual bool CheckCollapse() const = 0;

    /**
     * @brief Test whether interior controls project between the endpoints.
     * @return True when the interior controls lie between the endpoint projections.
     */
    virtual bool ControlsInside() const = 0;

    /**
     * @brief Evaluate the tangent in increasing parameter order.
     * @param t Normalized curve parameter.
     * @return Direction in path units.
     */
    virtual DoubleVector DxdyAtT(double t) const = 0;

    /**
     * @brief Reject disjoint convex hulls before refining the parameter intervals.
     * @param other Other geometry participating in the comparison.
     * @param isLinear Receives whether the control hull is effectively a line.
     * @return True when further intersection testing is necessary.
     */
    virtual bool HullIntersects(const DQuad& other, bool* isLinear) const = 0;

    /**
     * @brief Reject disjoint convex hulls before refining the parameter intervals.
     * @param other Other geometry participating in the comparison.
     * @param isLinear Receives whether the control hull is effectively a line.
     * @return True when further intersection testing is necessary.
     */
    virtual bool HullIntersects(const DConic& other, bool* isLinear) const = 0;

    /**
     * @brief Reject disjoint convex hulls before refining the parameter intervals.
     * @param other Other geometry participating in the comparison.
     * @param isLinear Receives whether the control hull is effectively a line.
     * @return True when further intersection testing is necessary.
     */
    virtual bool HullIntersects(const DCubic& other, bool* isLinear) const = 0;

    /**
     * @brief Reject disjoint convex hulls before refining the parameter intervals.
     * @param other Other geometry participating in the comparison.
     * @param isLinear Receives whether the control hull is effectively a line.
     * @return True when further intersection testing is necessary.
     */
    virtual bool HullIntersects(const TCurve& other, bool* isLinear) const = 0;

    /**
     * @brief Solve for contacts between this curve and a directed line.
     * @param i Receives positions and matching curve parameters.
     * @param line Directed line used for projection or intersection.
     * @return Number of accepted contacts.
     */
    virtual int IntersectRay(Intersections* i, const DLine& line) const = 0;

    /**
     * @brief Identify the rational quadratic representation.
     * @return True when the active curve is rational quadratic.
     */
    virtual bool IsConic() const = 0;

    /**
     * @brief Allocate a matching concrete curve for subdivision.
     * @param arena Arena that owns the returned fragment.
     * @return Borrowed storage valid until the owning arena is destroyed.
     */
    virtual TCurve* Make(Arena& arena) const = 0;

    /**
     * @brief Bound the number of isolated contacts supported by the curve.
     * @return Number of accepted contacts.
     */
    virtual int MaxIntersections() const = 0;

    /**
     * @brief Select the two controls opposite a chosen triangle vertex.
     * @param oddMan Index of the control to exclude.
     * @param endPt Receives the two remaining controls.
     */
    virtual void OtherPts(int oddMan, const DoublePoint* endPt[2]) const = 0;

    /**
     * @brief Count the controls including both endpoints.
     * @return Number of controls including both endpoints.
     */
    virtual int PointCount() const = 0;

    /**
     * @brief Locate the final control in the current curve representation.
     * @return Last control index.
     */
    virtual int PointLast() const = 0;

    /**
     * @brief Evaluate the curve at a normalized parameter.
     * @param t Normalized curve parameter.
     * @return Position in path coordinates.
     */
    virtual DoublePoint PtAtT(double t) const = 0;

    /**
     * @brief Compute an enclosure from the supplied geometry.
     * @param bounds Axis-aligned limits in path coordinates.
     */
    virtual void SetBounds(DoubleRect* bounds) const = 0;

    /**
     * @brief Restrict the Bézier controls to the requested parameter interval.
     * @param t1 First curve parameter.
     * @param t2 Second curve parameter.
     * @param curve Curve participating in the current calculation.
     */
    virtual void SubDivide(double t1, double t2, TCurve* curve) const = 0;
};

}

#endif
