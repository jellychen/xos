/**
 * @file cubic-base.h
 * @brief Cubic control polygon and parameter calculations.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_CUBIC_BASE_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_CUBIC_BASE_H

#include "../intersection/parameter-curve.h"
#include "point.h"

namespace XOS::Picasso::Detail::Boolean {

class Intersections;
class GraphGlobalState;
struct DConic;
struct DCubicPair;
struct DLine;
struct DQuad;
struct DoubleRect;

/**
 * @brief Cubic Bézier with four controls in increasing parameter order.
 */
struct DCubic {
    static const int point_count_       = 4;
    static const int point_last_        = point_count_ - 1;
    static const int max_intersections_ = 9;

    /**
     * @brief Selects the coordinate polynomial used to isolate roots.
     */
    enum SearchAxis {
        /**
         * @brief X axis for search axis.
         */
        X_AXIS,

        /**
         * @brief Y axis for search axis.
         */
        Y_AXIS
    };

    /**
     * @brief Detect a fragment whose controls have coalesced.
     * @return True when the fragment has no remaining geometric extent.
     */
    bool CheckCollapse() const {
        return pts_[0].ApproximatelyEqual(pts_[1]) && pts_[0].ApproximatelyEqual(pts_[2]) &&
               pts_[0].ApproximatelyEqual(pts_[3]);
    }

    /**
     * @brief Test whether interior controls project between the endpoints.
     * @return True when the interior controls lie between the endpoint projections.
     */
    bool ControlsInside() const {
        DoubleVector v01 = pts_[0] - pts_[1];
        DoubleVector v02 = pts_[0] - pts_[2];
        DoubleVector v03 = pts_[0] - pts_[3];
        DoubleVector v13 = pts_[1] - pts_[3];
        DoubleVector v23 = pts_[2] - pts_[3];
        return v03.Dot(v01) > 0 && v03.Dot(v02) > 0 && v03.Dot(v13) > 0 && v03.Dot(v23) > 0;
    }

    /**
     * @brief Identify the rational quadratic representation.
     * @return True when the active curve is rational quadratic.
     */
    static bool IsConic() {
        return false;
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
     * @brief Reconcile all incident endpoints at the same vertex.
     * @param endIndex Final index of the candidate range.
     * @param ctrlIndex Index of the interior control.
     * @param dstPt Receives the computed position.
     */
    void Align(int endIndex, int ctrlIndex, DoublePoint* dstPt) const;

    /**
     * @brief Refine a bracket on the curve by successive bisection.
     * @param min Lower bound for the active range.
     * @param max Upper bound for the active range.
     * @param axisIntercept Fixed coordinate of the intersecting axis-aligned line.
     * @param xAxis Whether the horizontal coordinate is selected.
     * @return Refined parameter within the search bracket.
     */
    double BinarySearch(double min, double max, double axisIntercept, SearchAxis xAxis) const;

    /**
     * @brief Estimate the precision supported by the scale of the control hull.
     * @return Distance tolerance scaled by the control extent.
     */
    double CalcPrecision() const;

    /**
     * @brief Split the control polygon at an interior parameter.
     * @param t Normalized curve parameter.
     * @return Adjacent fragments sharing the split point.
     */
    DCubicPair ChopAt(double t) const;

    /**
     * @brief Convert Bernstein controls to power basis coefficients.
     * @param src Source controls in path order.
     * @param coefficientA Polynomial coefficient A.
     * @param coefficientB Polynomial coefficient B.
     * @param coefficientC Polynomial coefficient C.
     * @param coefficientD Polynomial coefficient D.
     */
    static void Coefficients(
        const double* src,
        double*       coefficientA,
        double*       coefficientB,
        double*       coefficientC,
        double*       coefficientD);

    /**
     * @brief Collect parameters where a cubic needs separate graph edges.
     * @param pointsPtr Cursor into the source control sequence.
     * @param t Normalized curve parameter.
     * @return Number of distinct parameters written to the output array.
     */
    static int ComplexBreak(const FloatPoint pointsPtr[4], Scalar* t);

    /**
     * @brief Enumerate the extreme controls in hull order.
     * @param order Relative angular order of the two candidates.
     * @return Number of extreme controls retained.
     */
    int ConvexHull(char order[point_count_]) const;

    /**
     * @brief Evaluate the tangent in increasing parameter order.
     * @param t Normalized curve parameter.
     * @return Direction in path units.
     */
    DoubleVector DxdyAtT(double t) const;

    /**
     * @brief Test whether either coordinate stays between its endpoint values.
     * @return True when one axis has no extrema beyond its endpoint range.
     */
    bool EndsAreExtremaInXOrY() const;

    /**
     * @brief Solve for a vanishing derivative along the selected coordinate.
     * @param src Source controls in path order.
     * @param tValues Destination for the accepted parameters.
     * @return Number of distinct parameters written to the output array.
     */
    static int FindExtrema(const double src[], double tValues[2]);

    /**
     * @brief Locate parameters where the signed curvature changes sign.
     * @param tValues Destination for the accepted parameters.
     * @return Number of distinct parameters written to the output array.
     */
    int FindInflections(double tValues[2]) const;

    /**
     * @brief Locate parameters where the signed curvature changes sign.
     * @param a Source control sequence.
     * @param tValues Destination for the accepted parameters.
     * @return Number of distinct parameters written to the output array.
     */
    static int FindInflections(const FloatPoint a[point_count_], double tValues[2]) {
        DCubic cubic;
        return cubic.Set(a).FindInflections(tValues);
    }

    /**
     * @brief Locate stationary points of the squared tangent length.
     * @param tValues Destination for the accepted parameters.
     * @return Number of distinct parameters written to the output array.
     */
    int FindMaxCurvature(double tValues[]) const;

    /**
     * @brief Reject disjoint convex hulls before refining the parameter intervals.
     * @param c2 Second curve in the contact pair.
     * @param isLinear Receives whether the control hull is effectively a line.
     * @return True when further intersection testing is necessary.
     */
    bool HullIntersects(const DCubic& c2, bool* isLinear) const;

    /**
     * @brief Reject disjoint convex hulls before refining the parameter intervals.
     * @param conic Rational quadratic controls and weight.
     * @param isLinear Receives whether the control hull is effectively a line.
     * @return True when further intersection testing is necessary.
     */
    bool HullIntersects(const DConic& conic, bool* isLinear) const;

    /**
     * @brief Reject disjoint convex hulls before refining the parameter intervals.
     * @param quad Quadratic controls in path order.
     * @param isLinear Receives whether the control hull is effectively a line.
     * @return True when further intersection testing is necessary.
     */
    bool HullIntersects(const DQuad& quad, bool* isLinear) const;

    /**
     * @brief Reject disjoint convex hulls before refining the parameter intervals.
     * @param pts Control points in path order.
     * @param ptCount Number of controls including endpoints.
     * @param isLinear Receives whether the control hull is effectively a line.
     * @return True when further intersection testing is necessary.
     */
    bool HullIntersects(const DoublePoint* pts, int ptCount, bool* isLinear) const;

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
     * @param index Zero-based position in the active range.
     * @param o1Pts Controls of the first source curve.
     */
    void OtherPts(int index, const DoublePoint* o1Pts[point_count_ - 1]) const;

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
     * @param coefficientD Polynomial coefficient D.
     * @param s Fourth scalar operand.
     * @return Number of distinct parameters written to the output array.
     */
    static int RootsReal(
        double coefficientA,
        double coefficientB,
        double coefficientC,
        double coefficientD,
        double s[3]);

    /**
     * @brief Retain distinct roots within the unit parameter interval.
     * @param coefficientA Polynomial coefficient A.
     * @param coefficientB Polynomial coefficient B.
     * @param coefficientC Polynomial coefficient C.
     * @param coefficientD Polynomial coefficient D.
     * @param t Normalized curve parameter.
     * @return Number of distinct parameters written to the output array.
     */
    static int RootsValidT(
        const double coefficientA,
        const double coefficientB,
        const double coefficientC,
        double       coefficientD,
        double       t[3]);

    /**
     * @brief Isolate solutions within the selected parameter bracket.
     * @param extremeTs Parameters at which a coordinate reaches an extremum.
     * @param extrema Output array for interior extrema.
     * @param axisIntercept Fixed coordinate of the intersecting axis-aligned line.
     * @param xAxis Whether the horizontal coordinate is selected.
     * @param validRoots Output array for roots in the unit parameter interval.
     * @return Number of roots found in the requested range.
     */
    int SearchRoots(
        double     extremeTs[6],
        int        extrema,
        double     axisIntercept,
        SearchAxis xAxis,
        double*    validRoots) const;

    /**
     * @brief Round the control sequence to single precision and check representability.
     * @param pts Control points in path order.
     * @return False if narrowing produced a nonfinite coordinate.
     */
    bool ToFloatPoints(FloatPoint* pts) const;
    /**
     * @brief Compute crossings at a fixed vertical coordinate.
     * @param yIntercept Vertical position of the horizontal probe.
     * @param roots Caller storage for distinct real solutions.
     * @return Number of accepted contacts.
     */
    int HorizontalIntersect(double yIntercept, double roots[3]) const;
    /**
     * @brief Compute crossings at a fixed horizontal coordinate.
     * @param xIntercept Horizontal position of the vertical probe.
     * @param roots Caller storage for distinct real solutions.
     * @return Number of accepted contacts.
     */
    int VerticalIntersect(double xIntercept, double roots[3]) const;

    /*
     * add debug only global pointer so asserts can be skipped by fuzzers
     */

    /**
     * @brief Replace the stored geometry with the supplied components.
     * @param pts Control points in path order.
     * @return Borrowed dcubic within the current operation.
     */
    const DCubic& Set(const FloatPoint pts[point_count_]) {
        pts_[0] = pts[0];
        pts_[1] = pts[1];
        pts_[2] = pts[2];
        pts_[3] = pts[3];

        return *this;
    }

    /**
     * @brief Restrict the Bézier controls to the requested parameter interval.
     * @param t1 First curve parameter.
     * @param t2 Second curve parameter.
     * @return Restricted curve in the original coordinate space.
     */
    DCubic SubDivide(double t1, double t2) const;

    /**
     * @brief Restrict the Bézier controls to the requested parameter interval.
     * @param t1 First curve parameter.
     * @param t2 Second curve parameter.
     * @param c Control geometry in path coordinates.
     */
    void SubDivide(double t1, double t2, DCubic* c) const {
        *c = this->SubDivide(t1, t2);
    }

    /**
     * @brief Restrict the Bézier controls to the requested parameter interval.
     * @param a Source control sequence.
     * @param t1 First curve parameter.
     * @param t2 Second curve parameter.
     * @return Restricted curve in the original coordinate space.
     */
    static DCubic SubDivide(const FloatPoint a[point_count_], double t1, double t2) {
        DCubic cubic;
        return cubic.Set(a).SubDivide(t1, t2);
    }

    /**
     * @brief Restrict the Bézier controls to the requested parameter interval.
     * @param a Position in path coordinates.
     * @param d Position in path coordinates.
     * @param t1 First curve parameter.
     * @param t2 Second curve parameter.
     * @param dst Caller storage for the resulting controls.
     */
    void SubDivide(
        const DoublePoint& a,
        const DoublePoint& d,
        double             t1,
        double             t2,
        DoublePoint        dst[2]) const;

    /**
     * @brief Restrict the Bézier controls to the requested parameter interval.
     * @param pts Control points in path order.
     * @param a Position in path coordinates.
     * @param d Position in path coordinates.
     * @param t1 First curve parameter.
     * @param t2 Second curve parameter.
     * @param p Source control sequence.
     */
    static void SubDivide(
        const FloatPoint   pts[point_count_],
        const DoublePoint& a,
        const DoublePoint& d,
        double             t1,
        double             t2,
        DoublePoint        p[2]) {
        DCubic cubic;
        cubic.Set(pts).SubDivide(a, d, t1, t2, p);
    }

    /**
     * @brief Read the minimum vertical coordinate.
     * @param dCurve Double-precision control geometry.
     * @param startT Initial parameter along the source curve.
     * @param endT Terminal parameter along the source curve.
     * @param topPt Uppermost point in path coordinates.
     * @return Minimum vertical coordinate.
     */
    double Top(const DCubic& dCurve, double startT, double endT, DoublePoint* topPt) const;

    /**
     * @brief Enumerate corners clockwise from the top left in screen coordinates.
     * @return Rectangle corners in clockwise order.
     */
    DQuad            ToQuad() const;
    static const int precision_unit_;

    /**
     * @brief Controls in increasing parameter order.
     */
    DoublePoint pts_[point_count_];
};

}

#endif
