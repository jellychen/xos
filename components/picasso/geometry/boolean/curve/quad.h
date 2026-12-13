/**
 * @file quad.h
 * @brief Evaluate polynomial quadratic curves and solve their coordinate equations.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_QUAD_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_QUAD_H

#include "../intersection/parameter-curve.h"
#include "../storage.h"
#include "cubic.h"
#include "point.h"
#include "quad-pair.h"

namespace XOS::Picasso::Detail::Boolean {

class Intersections;
class GraphGlobalState;
struct DConic;
struct DLine;
struct DQuad;
struct DoubleRect;

/**
 * @brief Polynomial quadratic with a single interior control.
 */
struct DQuad {
    static const int point_count_       = 3;
    static const int point_last_        = point_count_ - 1;
    static const int max_intersections_ = 4;

    /**
     * @brief Controls in increasing parameter order.
     */
    DoublePoint pts_[point_count_];

    /**
     * @brief Detect a fragment whose controls have coalesced.
     * @return True when the fragment has no remaining geometric extent.
     */
    bool CheckCollapse() const {
        return pts_[0].ApproximatelyEqual(pts_[1]) && pts_[0].ApproximatelyEqual(pts_[2]);
    }

    /**
     * @brief Test whether interior controls project between the endpoints.
     * @return True when the interior controls lie between the endpoint projections.
     */
    bool ControlsInside() const {
        DoubleVector v01 = pts_[0] - pts_[1];
        DoubleVector v02 = pts_[0] - pts_[2];
        DoubleVector v12 = pts_[1] - pts_[2];
        return v02.Dot(v01) > 0 && v02.Dot(v12) > 0;
    }

    /**
     * @brief Reverse the orientation of the parameter mapping.
     * @return Reversed orientation.
     */
    DQuad Flip() const {
        DQuad result = {
            {pts_[2], pts_[1], pts_[0]}
        };
        return result;
    }

    /**
     * @brief Identify the rational quadratic representation.
     * @return True when the active curve is rational quadratic.
     */
    static bool IsConic() {
        return false;
    }

    /**
     * @brief Replace the stored geometry with the supplied components.
     * @param pts Control points in path order.
     * @return Borrowed dquad within the current operation.
     */
    const DQuad& Set(const FloatPoint pts[point_count_]) {
        pts_[0] = pts[0];
        pts_[1] = pts[1];
        pts_[2] = pts[2];

        return *this;
    }

    /**
     * @brief Access an indexed component of the stored geometry.
     * @param n Zero-based component index.
     * @return The indexed component, borrowed for reference results.
     */
    const DoublePoint& operator[](int n) const {
        return pts_[n];
    }

    /**
     * @brief Access an indexed component of the stored geometry.
     * @param n Zero-based component index.
     * @return The indexed component, borrowed for reference results.
     */
    DoublePoint& operator[](int n) {
        return pts_[n];
    }

    /**
     * @brief Retain roots within the unit parameter range.
     * @param s First scalar operand.
     * @param realRoots Candidate roots before parameter filtering.
     * @param t Normalized curve parameter.
     * @return Number of accepted parameters.
     */
    static int AddValidTs(double s[], int realRoots, double* t);

    /**
     * @brief Reconcile all incident endpoints at the same vertex.
     * @param endIndex Final index of the candidate range.
     * @param dstPt Receives the computed position.
     */
    void Align(int endIndex, DoublePoint* dstPt) const;

    /**
     * @brief Split the control polygon at an interior parameter.
     * @param t Normalized curve parameter.
     * @return Adjacent fragments sharing the split point.
     */
    DQuadPair ChopAt(double t) const;

    /**
     * @brief Evaluate the tangent in increasing parameter order.
     * @param t Normalized curve parameter.
     * @return Direction in path units.
     */
    DoubleVector DxdyAtT(double t) const;

    /**
     * @brief Solve for a vanishing derivative along the selected coordinate.
     * @param src Source controls in path order.
     * @param tValue Destination for the accepted parameter.
     * @return Number of distinct parameters written to the output array.
     */
    static int FindExtrema(const double src[], double tValue[1]);
    /**
     * @brief Compute crossings at a fixed vertical coordinate.
     * @param yIntercept Vertical position of the horizontal probe.
     * @param roots Caller storage for distinct real solutions.
     * @return Number of accepted contacts.
     */
    int HorizontalIntersect(double yIntercept, double roots[2]) const;

    /**
     * @brief Reject disjoint convex hulls before refining the parameter intervals.
     * @param q2 Second quadratic in the pair.
     * @param isLinear Receives whether the control hull is effectively a line.
     * @return True when further intersection testing is necessary.
     */
    bool HullIntersects(const DQuad& q2, bool* isLinear) const;

    /**
     * @brief Reject disjoint convex hulls before refining the parameter intervals.
     * @param conic Rational quadratic controls and weight.
     * @param isLinear Receives whether the control hull is effectively a line.
     * @return True when further intersection testing is necessary.
     */
    bool HullIntersects(const DConic& conic, bool* isLinear) const;

    /**
     * @brief Reject disjoint convex hulls before refining the parameter intervals.
     * @param cubic Cubic controls in path order.
     * @param isLinear Receives whether the control hull is effectively a line.
     * @return True when further intersection testing is necessary.
     */
    bool HullIntersects(const DCubic& cubic, bool* isLinear) const;

    /**
     * @brief Test whether the geometry is linear.
     * @param startIndex Index of the initial control.
     * @param endIndex Final index of the candidate range.
     * @return True when the geometry is linear.
     */
    bool IsLinear(int startIndex, int endIndex) const;

    /**
     * @brief Bound the number of isolated contacts supported by the curve.
     * @return Number of accepted contacts.
     */
    static int MaxIntersections() {
        return max_intersections_;
    }

    /**
     * @brief Check whether horizontal motion reverses inside the interval.
     * @return True when horizontal motion has no internal reversal.
     */
    bool MonotonicInX() const;

    /**
     * @brief Check whether vertical motion reverses inside the interval.
     * @return True when vertical motion has no internal reversal.
     */
    bool MonotonicInY() const;

    /**
     * @brief Select the two controls opposite a chosen triangle vertex.
     * @param oddMan Index of the control to exclude.
     * @param endPt Receives the two remaining controls.
     */
    void OtherPts(int oddMan, const DoublePoint* endPt[2]) const;

    /**
     * @brief Count the controls including both endpoints.
     * @return Number of controls including both endpoints.
     */
    static int PointCount() {
        return point_count_;
    }

    /**
     * @brief Locate the final control in the current curve representation.
     * @return Last control index.
     */
    static int PointLast() {
        return point_last_;
    }

    /**
     * @brief Evaluate the curve at a normalized parameter.
     * @param t Normalized curve parameter.
     * @return Position in path coordinates.
     */
    DoublePoint PtAtT(double t) const;

    /**
     * @brief Solve the polynomial over the real numbers.
     * @param coefficientA Polynomial coefficient A.
     * @param coefficientB Polynomial coefficient B.
     * @param coefficientC Polynomial coefficient C.
     * @param s Fourth scalar operand.
     * @return Number of distinct parameters written to the output array.
     */
    static int
    RootsReal(double coefficientA, double coefficientB, double coefficientC, double s[2]);

    /**
     * @brief Retain distinct roots within the unit parameter interval.
     * @param coefficientA Polynomial coefficient A.
     * @param coefficientB Polynomial coefficient B.
     * @param coefficientC Polynomial coefficient C.
     * @param t Normalized curve parameter.
     * @return Number of distinct parameters written to the output array.
     */
    static int RootsValidT(
        const double coefficientA,
        const double coefficientB,
        const double coefficientC,
        double       t[2]);

    /**
     * @brief Compute the implicit line coefficients from two controls.
     * @param quad Quadratic controls in path order.
     * @param a Second scalar operand.
     * @param b Third scalar operand.
     * @param c Fourth scalar operand.
     */
    static void SetABC(const double* quad, double* a, double* b, double* c);

    /**
     * @brief Restrict the Bézier controls to the requested parameter interval.
     * @param t1 First curve parameter.
     * @param t2 Second curve parameter.
     * @return Restricted curve in the original coordinate space.
     */
    DQuad SubDivide(double t1, double t2) const;

    /**
     * @brief Restrict the Bézier controls to the requested parameter interval.
     * @param t1 First curve parameter.
     * @param t2 Second curve parameter.
     * @param quad Quadratic controls in path order.
     */
    void SubDivide(double t1, double t2, DQuad* quad) const {
        *quad = this->SubDivide(t1, t2);
    }

    /**
     * @brief Restrict the Bézier controls to the requested parameter interval.
     * @param a Source control sequence.
     * @param t1 First curve parameter.
     * @param t2 Second curve parameter.
     * @return Restricted curve in the original coordinate space.
     */
    static DQuad SubDivide(const FloatPoint a[point_count_], double t1, double t2) {
        DQuad quad;
        quad.Set(a);
        return quad.SubDivide(t1, t2);
    }

    /**
     * @brief Restrict the Bézier controls to the requested parameter interval.
     * @param a Position in path coordinates.
     * @param c Position in path coordinates.
     * @param t1 First curve parameter.
     * @param t2 Second curve parameter.
     * @return Restricted curve in the original coordinate space.
     */
    DoublePoint SubDivide(const DoublePoint& a, const DoublePoint& c, double t1, double t2) const;

    /**
     * @brief Restrict the Bézier controls to the requested parameter interval.
     * @param pts Control points in path order.
     * @param a Position in path coordinates.
     * @param c Position in path coordinates.
     * @param t1 First curve parameter.
     * @param t2 Second curve parameter.
     * @return Restricted curve in the original coordinate space.
     */
    static DoublePoint SubDivide(
        const FloatPoint   pts[point_count_],
        const DoublePoint& a,
        const DoublePoint& c,
        double             t1,
        double             t2) {
        DQuad quad;
        quad.Set(pts);
        return quad.SubDivide(a, c, t1, t2);
    }

    /**
     * @brief Compute crossings at a fixed horizontal coordinate.
     * @param xIntercept Horizontal position of the vertical probe.
     * @param roots Caller storage for distinct real solutions.
     * @return Number of accepted contacts.
     */
    int VerticalIntersect(double xIntercept, double roots[2]) const;

    /*
     * utilities callable by the user from the debugger when the implementation code is linked in
     */
};

/**
 * @brief Adapts quadratic controls to the common subdivision interface.
 */
class TQuad : public TCurve {
public:

    /**
     * @brief Polynomial quadratic controls.
     */
    DQuad quad_;

    /**
     * @brief Prepare quadratic controls for interval subdivision.
     */
    TQuad() {
    }

    /**
     * @brief Prepare quadratic controls for interval subdivision.
     * @param q Control geometry in path coordinates.
     */
    TQuad(const DQuad& q) : quad_(q) {
    }

    /**
     * @brief Access an indexed component of the stored geometry.
     * @param n Zero-based component index.
     * @return The indexed component, borrowed for reference results.
     */
    const DoublePoint& operator[](int n) const override {
        return quad_[n];
    }

    /**
     * @brief Access an indexed component of the stored geometry.
     * @param n Zero-based component index.
     * @return The indexed component, borrowed for reference results.
     */
    DoublePoint& operator[](int n) override {
        return quad_[n];
    }

    /**
     * @brief Detect a fragment whose controls have coalesced.
     * @return True when the fragment has no remaining geometric extent.
     */
    bool CheckCollapse() const override {
        return quad_.CheckCollapse();
    }

    /**
     * @brief Test whether interior controls project between the endpoints.
     * @return True when the interior controls lie between the endpoint projections.
     */
    bool ControlsInside() const override {
        return quad_.ControlsInside();
    }

    /**
     * @brief Evaluate the tangent in increasing parameter order.
     * @param t Normalized curve parameter.
     * @return Direction in path units.
     */
    DoubleVector DxdyAtT(double t) const override {
        return quad_.DxdyAtT(t);
    }

    /**
     * @brief Reject disjoint convex hulls before refining the parameter intervals.
     * @param quad Quadratic controls in path order.
     * @param isLinear Receives whether the control hull is effectively a line.
     * @return True when further intersection testing is necessary.
     */
    bool HullIntersects(const DQuad& quad, bool* isLinear) const override {
        return quad.HullIntersects(quad_, isLinear);
    }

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
    bool HullIntersects(const DCubic& cubic, bool* isLinear) const override;

    /**
     * @brief Reject disjoint convex hulls before refining the parameter intervals.
     * @param curve Curve participating in the current calculation.
     * @param isLinear Receives whether the control hull is effectively a line.
     * @return True when further intersection testing is necessary.
     */
    bool HullIntersects(const TCurve& curve, bool* isLinear) const override {
        return curve.HullIntersects(quad_, isLinear);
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
        return heap.Make<TQuad>();
    }

    /**
     * @brief Bound the number of isolated contacts supported by the curve.
     * @return Number of accepted contacts.
     */
    int MaxIntersections() const override {
        return DQuad::max_intersections_;
    }

    /**
     * @brief Select the two controls opposite a chosen triangle vertex.
     * @param oddMan Index of the control to exclude.
     * @param endPt Receives the two remaining controls.
     */
    void OtherPts(int oddMan, const DoublePoint* endPt[2]) const override {
        quad_.OtherPts(oddMan, endPt);
    }

    /**
     * @brief Count the controls including both endpoints.
     * @return Number of controls including both endpoints.
     */
    int PointCount() const override {
        return DQuad::point_count_;
    }

    /**
     * @brief Locate the final control in the current curve representation.
     * @return Last control index.
     */
    int PointLast() const override {
        return DQuad::point_last_;
    }

    /**
     * @brief Evaluate the curve at a normalized parameter.
     * @param t Normalized curve parameter.
     * @return Position in path coordinates.
     */
    DoublePoint PtAtT(double t) const override {
        return quad_.PtAtT(t);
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
        ((TQuad*)curve)->quad_ = quad_.SubDivide(t1, t2);
    }
};

}

#endif
