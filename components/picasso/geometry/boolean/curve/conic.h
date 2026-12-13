/**
 * @file conic.h
 * @brief Evaluate and restrict weighted quadratic Bézier curves.
 */

/*
 * Copyright 2015 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_CONIC_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_CONIC_H

#include "../intersection/parameter-curve.h"
#include "../storage.h"
#include "point.h"
#include "quad.h"

namespace XOS::Picasso::Detail::Boolean {

class Intersections;
class GraphGlobalState;
struct DCubic;
struct DLine;
struct DoubleRect;

/**
 * @brief Rational quadratic with a weighted middle control.
 */
struct DConic {
    static const int point_count_       = 3;
    static const int point_last_        = point_count_ - 1;
    static const int max_intersections_ = 4;

    /**
     * @brief Controls in increasing parameter order.
     */
    DQuad pts_;

    /**
     * @brief Rational weight used only for conic segments.
     */
    Scalar weight_;

    /**
     * @brief Detect a fragment whose controls have coalesced.
     * @return True when the fragment has no remaining geometric extent.
     */
    bool CheckCollapse() const {
        return pts_.CheckCollapse();
    }

    /**
     * @brief Test whether interior controls project between the endpoints.
     * @return True when the interior controls lie between the endpoint projections.
     */
    bool ControlsInside() const {
        return pts_.ControlsInside();
    }

    /**
     * @brief Reverse the orientation of the parameter mapping.
     * @return Reversed orientation.
     */
    DConic Flip() const {
        DConic result = {{{pts_[2], pts_[1], pts_[0]}}, weight_};
        return result;
    }

    /**
     * @brief Identify the rational quadratic representation.
     * @return True when the active curve is rational quadratic.
     */
    static bool IsConic() {
        return true;
    }

    /**
     * @brief Replace the stored geometry with the supplied components.
     * @param pts Control points in path order.
     * @param weight Middle control weight, ignored for polynomial segments.
     * @return Borrowed dconic within the current operation.
     */
    const DConic& Set(const FloatPoint pts[point_count_], Scalar weight) {
        pts_.Set(pts);
        weight_ = weight;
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
    static int AddValidTs(double s[], int realRoots, double* t) {
        return DQuad::AddValidTs(s, realRoots, t);
    }

    /**
     * @brief Reconcile all incident endpoints at the same vertex.
     * @param endIndex Final index of the candidate range.
     * @param dstPt Receives the computed position.
     */
    void Align(int endIndex, DoublePoint* dstPt) const {
        pts_.Align(endIndex, dstPt);
    }

    /**
     * @brief Evaluate the tangent in increasing parameter order.
     * @param t Normalized curve parameter.
     * @return Direction in path units.
     */
    DoubleVector DxdyAtT(double t) const;

    /**
     * @brief Solve for a vanishing derivative along the selected coordinate.
     * @param src Source controls in path order.
     * @param w Rational weight of the middle control.
     * @param t Normalized curve parameter.
     * @return Number of distinct parameters written to the output array.
     */
    static int FindExtrema(const double src[], Scalar w, double t[1]);

    /**
     * @brief Reject disjoint convex hulls before refining the parameter intervals.
     * @param quad Quadratic controls in path order.
     * @param isLinear Receives whether the control hull is effectively a line.
     * @return True when further intersection testing is necessary.
     */
    bool HullIntersects(const DQuad& quad, bool* isLinear) const {
        return pts_.HullIntersects(quad, isLinear);
    }

    /**
     * @brief Reject disjoint convex hulls before refining the parameter intervals.
     * @param conic Rational quadratic controls and weight.
     * @param isLinear Receives whether the control hull is effectively a line.
     * @return True when further intersection testing is necessary.
     */
    bool HullIntersects(const DConic& conic, bool* isLinear) const {
        return pts_.HullIntersects(conic.pts_, isLinear);
    }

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
    bool IsLinear(int startIndex, int endIndex) const {
        return pts_.IsLinear(startIndex, endIndex);
    }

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
    bool MonotonicInX() const {
        return pts_.MonotonicInX();
    }

    /**
     * @brief Check whether vertical motion reverses inside the interval.
     * @return True when vertical motion has no internal reversal.
     */
    bool MonotonicInY() const {
        return pts_.MonotonicInY();
    }

    /**
     * @brief Select the two controls opposite a chosen triangle vertex.
     * @param oddMan Index of the control to exclude.
     * @param endPt Receives the two remaining controls.
     */
    void OtherPts(int oddMan, const DoublePoint* endPt[2]) const {
        pts_.OtherPts(oddMan, endPt);
    }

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
     * @param t Normalized curve parameter.
     * @return Number of distinct parameters written to the output array.
     */
    static int
    RootsReal(double coefficientA, double coefficientB, double coefficientC, double t[2]) {
        return DQuad::RootsReal(coefficientA, coefficientB, coefficientC, t);
    }

    /**
     * @brief Retain distinct roots within the unit parameter interval.
     * @param coefficientA Polynomial coefficient A.
     * @param coefficientB Polynomial coefficient B.
     * @param coefficientC Polynomial coefficient C.
     * @param s Fourth scalar operand.
     * @return Number of distinct parameters written to the output array.
     */
    static int RootsValidT(
        const double coefficientA,
        const double coefficientB,
        const double coefficientC,
        double       s[2]) {
        return DQuad::RootsValidT(coefficientA, coefficientB, coefficientC, s);
    }

    /**
     * @brief Restrict the Bézier controls to the requested parameter interval.
     * @param t1 First curve parameter.
     * @param t2 Second curve parameter.
     * @return Restricted curve in the original coordinate space.
     */
    DConic SubDivide(double t1, double t2) const;

    /**
     * @brief Restrict the Bézier controls to the requested parameter interval.
     * @param t1 First curve parameter.
     * @param t2 Second curve parameter.
     * @param c Third scalar operand.
     */
    void SubDivide(double t1, double t2, DConic* c) const {
        *c = this->SubDivide(t1, t2);
    }

    /**
     * @brief Restrict the Bézier controls to the requested parameter interval.
     * @param a Source control sequence.
     * @param weight Middle control weight, ignored for polynomial segments.
     * @param t1 First curve parameter.
     * @param t2 Second curve parameter.
     * @return Restricted curve in the original coordinate space.
     */
    static DConic SubDivide(const FloatPoint a[point_count_], Scalar weight, double t1, double t2) {
        DConic conic;
        conic.Set(a, weight);
        return conic.SubDivide(t1, t2);
    }

    /**
     * @brief Restrict the Bézier controls to the requested parameter interval.
     * @param a Position in path coordinates.
     * @param c Position in path coordinates.
     * @param t1 First curve parameter.
     * @param t2 Second curve parameter.
     * @param weight Middle control weight, ignored for polynomial segments.
     * @return Restricted curve in the original coordinate space.
     */
    DoublePoint SubDivide(
        const DoublePoint& a,
        const DoublePoint& c,
        double             t1,
        double             t2,
        Scalar*            weight) const;

    /**
     * @brief Restrict the Bézier controls to the requested parameter interval.
     * @param pts Control points in path order.
     * @param weight Middle control weight, ignored for polynomial segments.
     * @param a Position in path coordinates.
     * @param c Position in path coordinates.
     * @param t1 First curve parameter.
     * @param t2 Second curve parameter.
     * @param newWeight Conic weight after subdivision.
     * @return Restricted curve in the original coordinate space.
     */
    static DoublePoint SubDivide(
        const FloatPoint   pts[point_count_],
        Scalar             weight,
        const DoublePoint& a,
        const DoublePoint& c,
        double             t1,
        double             t2,
        Scalar*            newWeight) {
        DConic conic;
        conic.Set(pts, weight);
        return conic.SubDivide(a, c, t1, t2, newWeight);
    }

    /*
     * utilities callable by the user from the debugger when the implementation code is linked in
     */
};

/**
 * @brief Adapts rational quadratic controls to the common subdivision interface.
 */
class TConic : public TCurve {
public:

    /**
     * @brief Weighted quadratic controls.
     */
    DConic conic_;

    /**
     * @brief Prepare weighted controls for interval subdivision.
     */
    TConic() {
    }

    /**
     * @brief Prepare weighted controls for interval subdivision.
     * @param c First scalar operand.
     */
    TConic(const DConic& c) : conic_(c) {
    }

    /**
     * @brief Access an indexed component of the stored geometry.
     * @param n Zero-based component index.
     * @return The indexed component, borrowed for reference results.
     */
    const DoublePoint& operator[](int n) const override {
        return conic_[n];
    }

    /**
     * @brief Access an indexed component of the stored geometry.
     * @param n Zero-based component index.
     * @return The indexed component, borrowed for reference results.
     */
    DoublePoint& operator[](int n) override {
        return conic_[n];
    }

    /**
     * @brief Detect a fragment whose controls have coalesced.
     * @return True when the fragment has no remaining geometric extent.
     */
    bool CheckCollapse() const override {
        return conic_.CheckCollapse();
    }

    /**
     * @brief Test whether interior controls project between the endpoints.
     * @return True when the interior controls lie between the endpoint projections.
     */
    bool ControlsInside() const override {
        return conic_.ControlsInside();
    }

    /**
     * @brief Evaluate the tangent in increasing parameter order.
     * @param t Normalized curve parameter.
     * @return Direction in path units.
     */
    DoubleVector DxdyAtT(double t) const override {
        return conic_.DxdyAtT(t);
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
    bool HullIntersects(const DConic& conic, bool* isLinear) const override {
        return conic.HullIntersects(conic_, isLinear);
    }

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
        return curve.HullIntersects(conic_, isLinear);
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
        return true;
    }

    /**
     * @brief Allocate a matching concrete curve for subdivision.
     * @param heap Arena for interval and contact records.
     * @return Borrowed storage valid until the owning arena is destroyed.
     */
    TCurve* Make(Arena& heap) const override {
        return heap.Make<TConic>();
    }

    /**
     * @brief Bound the number of isolated contacts supported by the curve.
     * @return Number of accepted contacts.
     */
    int MaxIntersections() const override {
        return DConic::max_intersections_;
    }

    /**
     * @brief Select the two controls opposite a chosen triangle vertex.
     * @param oddMan Index of the control to exclude.
     * @param endPt Receives the two remaining controls.
     */
    void OtherPts(int oddMan, const DoublePoint* endPt[2]) const override {
        conic_.OtherPts(oddMan, endPt);
    }

    /**
     * @brief Count the controls including both endpoints.
     * @return Number of controls including both endpoints.
     */
    int PointCount() const override {
        return DConic::point_count_;
    }

    /**
     * @brief Locate the final control in the current curve representation.
     * @return Last control index.
     */
    int PointLast() const override {
        return DConic::point_last_;
    }

    /**
     * @brief Evaluate the curve at a normalized parameter.
     * @param t Normalized curve parameter.
     * @return Position in path coordinates.
     */
    DoublePoint PtAtT(double t) const override {
        return conic_.PtAtT(t);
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
        ((TConic*)curve)->conic_ = conic_.SubDivide(t1, t2);
    }
};

}

#endif
