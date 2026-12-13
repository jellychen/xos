/**
 * @file curve.h
 * @brief Evaluate positions, derivatives and ray contacts by curve degree.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_CURVE_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_CURVE_CURVE_H

#include "../intersection/intersections.h"
#include "../storage.h"
#include "arithmetic.h"
#include "conic.h"
#include "cubic.h"
#include "graph-curve.h"
#include "line.h"
#include "point.h"
#include "quad.h"

namespace XOS::Picasso::Detail::Boolean {

struct GraphBounds;

/**
 * @brief Shares storage for curve variants indexed by the segment verb.
 */
struct DCurve {
    union {
        /**
         * @brief Directed line endpoints.
         */
        DLine line_;

        /**
         * @brief Polynomial quadratic controls.
         */
        DQuad quad_;

        /**
         * @brief Weighted quadratic controls.
         */
        DConic conic_;

        /**
         * @brief Polynomial cubic controls.
         */
        DCubic cubic_;
    };

    /**
     * @brief Access an indexed component of the stored geometry.
     * @param n Zero-based component index.
     * @return The indexed component, borrowed for reference results.
     */
    const DoublePoint& operator[](int n) const {
        return cubic_[n];
    }

    /**
     * @brief Access an indexed component of the stored geometry.
     * @param n Zero-based component index.
     * @return The indexed component, borrowed for reference results.
     */
    DoublePoint& operator[](int n) {
        return cubic_[n];
    }

    /**
     * @brief Project the candidate onto the nearby curve.
     * @param verb Command selecting the curve degree and storage layout.
     * @param xy Position to test in path coordinates.
     * @param opp Corresponding geometry on the other side of the contact.
     * @return Candidate parameter or a negative value on a miss.
     */
    double NearPoint(ContourPath::Verb verb, const DoublePoint& xy, const DoublePoint& opp) const;

    /**
     * @brief Record the conic bounds.
     * @param curve Curve participating in the current calculation.
     * @param curveWeight Weight of the rational quadratic control.
     * @param tStart Lower limit of the parameter interval.
     * @param tEnd Upper limit of the parameter interval.
     * @param bounds Axis-aligned limits in path coordinates.
     */
    void SetConicBounds(
        const FloatPoint curve[3],
        Scalar           curveWeight,
        double           tStart,
        double           tEnd,
        GraphBounds*     bounds);

    /**
     * @brief Record the cubic bounds.
     * @param curve Curve participating in the current calculation.
     * @param weight Middle control weight, ignored for polynomial segments.
     * @param tStart Lower limit of the parameter interval.
     * @param tEnd Upper limit of the parameter interval.
     * @param bounds Axis-aligned limits in path coordinates.
     */
    void SetCubicBounds(
        const FloatPoint curve[4],
        Scalar           weight,
        double           tStart,
        double           tEnd,
        GraphBounds*     bounds);

    /**
     * @brief Record the quadratic bounds.
     * @param curve Curve participating in the current calculation.
     * @param weight Middle control weight, ignored for polynomial segments.
     * @param tStart Lower limit of the parameter interval.
     * @param tEnd Upper limit of the parameter interval.
     * @param bounds Axis-aligned limits in path coordinates.
     */
    void SetQuadBounds(
        const FloatPoint curve[3],
        Scalar           weight,
        double           tStart,
        double           tEnd,
        GraphBounds*     bounds);
};

/**
 * @brief Bounds a directed curve by rays through its control hull.
 */
class DCurveSweep {
public:

    /**
     * @brief Check whether the fragment has a nontrivial curved sweep.
     * @return True when the sweep represents a curved fragment.
     */
    bool IsCurve() const {
        return is_curve_;
    }

    /**
     * @brief Verify that the sweep rays enclose the control polygon.
     * @return True when the control rays enclose the curve.
     */
    bool IsOrdered() const {
        return ordered_;
    }

    /**
     * @brief Determine the limiting rays of the control polygon.
     * @param verb Command selecting the curve degree and storage layout.
     */
    void SetCurveHullSweep(ContourPath::Verb verb);

    /**
     * @brief Parametric geometry used by the current solver.
     */
    DCurve curve_;

    /**
     * @brief Rays bounding the angular extent of the control hull.
     */
    DoubleVector sweep_[2];

private:

    /**
     * @brief Whether the sweep has nonzero angular extent.
     */
    bool is_curve_;

    /*
     * cleared when a cubic's control point isn't between the sweep vectors
     */

    /**
     * @brief Whether the control directions fit the angular sweep.
     */
    bool ordered_;
};

/**
 * @brief Evaluate the line position in path coordinates.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param t Normalized curve parameter.
 * @return Position in path coordinates.
 */
inline DoublePoint DlineXyAtT(const FloatPoint a[2], [[maybe_unused]] Scalar weight, double t) {
    DLine line;
    line.Set(a);
    return line.PtAtT(t);
}

/**
 * @brief Evaluate the quadratic position in path coordinates.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param t Normalized curve parameter.
 * @return Position in path coordinates.
 */
inline DoublePoint DquadXyAtT(const FloatPoint a[3], [[maybe_unused]] Scalar weight, double t) {
    DQuad quad;
    quad.Set(a);
    return quad.PtAtT(t);
}

/**
 * @brief Evaluate the rational quadratic position in path coordinates.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param t Normalized curve parameter.
 * @return Position in path coordinates.
 */
inline DoublePoint DconicXyAtT(const FloatPoint a[3], Scalar weight, double t) {
    DConic conic;
    conic.Set(a, weight);
    return conic.PtAtT(t);
}

/**
 * @brief Evaluate the cubic position in path coordinates.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param t Normalized curve parameter.
 * @return Position in path coordinates.
 */
inline DoublePoint DcubicXyAtT(const FloatPoint a[4], [[maybe_unused]] Scalar weight, double t) {
    DCubic cubic;
    cubic.Set(a);
    return cubic.PtAtT(t);
}

/**
 * @brief Double positions from normalized input controls.
 */
inline DoublePoint (*const kCurveDPointAtT[])(const FloatPoint[], Scalar, double) =
    {nullptr, DlineXyAtT, DquadXyAtT, DconicXyAtT, DcubicXyAtT};

/**
 * @brief Evaluate the line position in path coordinates.
 * @param c Control geometry in path coordinates.
 * @param t Normalized curve parameter.
 * @return Position in path coordinates.
 */
inline DoublePoint DdlineXyAtT(const DCurve& c, double t) {
    return c.line_.PtAtT(t);
}

/**
 * @brief Evaluate the quadratic position in path coordinates.
 * @param c Control geometry in path coordinates.
 * @param t Normalized curve parameter.
 * @return Position in path coordinates.
 */
inline DoublePoint DdquadXyAtT(const DCurve& c, double t) {
    return c.quad_.PtAtT(t);
}

/**
 * @brief Evaluate the rational quadratic position in path coordinates.
 * @param c Control geometry in path coordinates.
 * @param t Normalized curve parameter.
 * @return Position in path coordinates.
 */
inline DoublePoint DdconicXyAtT(const DCurve& c, double t) {
    return c.conic_.PtAtT(t);
}

/**
 * @brief Evaluate the cubic position in path coordinates.
 * @param c Control geometry in path coordinates.
 * @param t Normalized curve parameter.
 * @return Position in path coordinates.
 */
inline DoublePoint DdcubicXyAtT(const DCurve& c, double t) {
    return c.cubic_.PtAtT(t);
}

/**
 * @brief Double positions from an already restricted curve.
 */
inline DoublePoint (*const kCurveDDPointAtT[])(const DCurve&, double) =
    {nullptr, DdlineXyAtT, DdquadXyAtT, DdconicXyAtT, DdcubicXyAtT};

/**
 * @brief Evaluate the line position in path coordinates.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param t Normalized curve parameter.
 * @return Position in path coordinates.
 */
inline FloatPoint FlineXyAtT(const FloatPoint a[2], Scalar weight, double t) {
    return DlineXyAtT(a, weight, t).AsFloatPoint();
}

/**
 * @brief Evaluate the quadratic position in path coordinates.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param t Normalized curve parameter.
 * @return Position in path coordinates.
 */
inline FloatPoint FquadXyAtT(const FloatPoint a[3], Scalar weight, double t) {
    return DquadXyAtT(a, weight, t).AsFloatPoint();
}

/**
 * @brief Evaluate the rational quadratic position in path coordinates.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param t Normalized curve parameter.
 * @return Position in path coordinates.
 */
inline FloatPoint FconicXyAtT(const FloatPoint a[3], Scalar weight, double t) {
    return DconicXyAtT(a, weight, t).AsFloatPoint();
}

/**
 * @brief Evaluate the cubic position in path coordinates.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param t Normalized curve parameter.
 * @return Position in path coordinates.
 */
inline FloatPoint FcubicXyAtT(const FloatPoint a[4], Scalar weight, double t) {
    return DcubicXyAtT(a, weight, t).AsFloatPoint();
}

/**
 * @brief Single-precision positions for output reconstruction.
 */
inline FloatPoint (*const kCurvePointAtT[])(const FloatPoint[], Scalar, double) =
    {nullptr, FlineXyAtT, FquadXyAtT, FconicXyAtT, FcubicXyAtT};

/**
 * @brief Evaluate the line tangent without normalizing its length.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param parameter Unused because the line has constant tangent.
 * @return Direction in path units.
 */
inline DoubleVector DlineDxdyAtT(
    const FloatPoint        a[2],
    [[maybe_unused]] Scalar weight,
    [[maybe_unused]] double parameter) {
    DLine line;
    line.Set(a);
    return line[1] - line[0];
}

/**
 * @brief Evaluate the quadratic tangent without normalizing its length.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param t Normalized curve parameter.
 * @return Direction in path units.
 */
inline DoubleVector DquadDxdyAtT(const FloatPoint a[3], [[maybe_unused]] Scalar weight, double t) {
    DQuad quad;
    quad.Set(a);
    return quad.DxdyAtT(t);
}

/**
 * @brief Evaluate the rational quadratic tangent without normalizing its length.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param t Normalized curve parameter.
 * @return Direction in path units.
 */
inline DoubleVector DconicDxdyAtT(const FloatPoint a[3], Scalar weight, double t) {
    DConic conic;
    conic.Set(a, weight);
    return conic.DxdyAtT(t);
}

/**
 * @brief Evaluate the cubic tangent without normalizing its length.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param t Normalized curve parameter.
 * @return Direction in path units.
 */
inline DoubleVector DcubicDxdyAtT(const FloatPoint a[4], [[maybe_unused]] Scalar weight, double t) {
    DCubic cubic;
    cubic.Set(a);
    return cubic.DxdyAtT(t);
}

/**
 * @brief Double tangents from normalized input controls.
 */
inline DoubleVector (*const kCurveDSlopeAtT[])(const FloatPoint[], Scalar, double) =
    {nullptr, DlineDxdyAtT, DquadDxdyAtT, DconicDxdyAtT, DcubicDxdyAtT};

/**
 * @brief Evaluate the line tangent without normalizing its length.
 * @param c Control geometry in path coordinates.
 * @param parameter Unused because the line has constant tangent.
 * @return Direction in path units.
 */
inline DoubleVector DdlineDxdyAtT(const DCurve& c, [[maybe_unused]] double parameter) {
    return c.line_.pts_[1] - c.line_.pts_[0];
}

/**
 * @brief Evaluate the quadratic tangent without normalizing its length.
 * @param c Control geometry in path coordinates.
 * @param t Normalized curve parameter.
 * @return Direction in path units.
 */
inline DoubleVector DdquadDxdyAtT(const DCurve& c, double t) {
    return c.quad_.DxdyAtT(t);
}

/**
 * @brief Evaluate the rational quadratic tangent without normalizing its length.
 * @param c Control geometry in path coordinates.
 * @param t Normalized curve parameter.
 * @return Direction in path units.
 */
inline DoubleVector DdconicDxdyAtT(const DCurve& c, double t) {
    return c.conic_.DxdyAtT(t);
}

/**
 * @brief Evaluate the cubic tangent without normalizing its length.
 * @param c Control geometry in path coordinates.
 * @param t Normalized curve parameter.
 * @return Direction in path units.
 */
inline DoubleVector DdcubicDxdyAtT(const DCurve& c, double t) {
    return c.cubic_.DxdyAtT(t);
}

/**
 * @brief Double tangents from an already restricted curve.
 */
inline DoubleVector (*const kCurveDDSlopeAtT[])(const DCurve&, double) =
    {nullptr, DdlineDxdyAtT, DdquadDxdyAtT, DdconicDxdyAtT, DdcubicDxdyAtT};

/**
 * @brief Test the horizontal extent of a line interval.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param startT Initial parameter along the source curve.
 * @param endT Terminal parameter along the source curve.
 * @return True when the interval has constant horizontal position.
 */
inline bool
LineIsVertical(const FloatPoint a[2], [[maybe_unused]] Scalar weight, double startT, double endT) {
    DLine line;
    line.Set(a);
    DoublePoint dst[2] = {line.PtAtT(startT), line.PtAtT(endT)};
    return AlmostEqualUlps(dst[0].x_, dst[1].x_);
}

/**
 * @brief Test the horizontal extent of a quadratic interval.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param startT Initial parameter along the source curve.
 * @param endT Terminal parameter along the source curve.
 * @return True when the interval has constant horizontal position.
 */
inline bool
QuadIsVertical(const FloatPoint a[3], [[maybe_unused]] Scalar weight, double startT, double endT) {
    DQuad quad;
    quad.Set(a);
    DQuad dst = quad.SubDivide(startT, endT);
    return AlmostEqualUlps(dst[0].x_, dst[1].x_) && AlmostEqualUlps(dst[1].x_, dst[2].x_);
}

/**
 * @brief Test the horizontal extent of a rational quadratic interval.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param startT Initial parameter along the source curve.
 * @param endT Terminal parameter along the source curve.
 * @return True when the interval has constant horizontal position.
 */
inline bool ConicIsVertical(const FloatPoint a[3], Scalar weight, double startT, double endT) {
    DConic conic;
    conic.Set(a, weight);
    DConic dst = conic.SubDivide(startT, endT);
    return AlmostEqualUlps(dst[0].x_, dst[1].x_) && AlmostEqualUlps(dst[1].x_, dst[2].x_);
}

/**
 * @brief Test the horizontal extent of a cubic interval.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param startT Initial parameter along the source curve.
 * @param endT Terminal parameter along the source curve.
 * @return True when the interval has constant horizontal position.
 */
inline bool
CubicIsVertical(const FloatPoint a[4], [[maybe_unused]] Scalar weight, double startT, double endT) {
    DCubic cubic;
    cubic.Set(a);
    DCubic dst = cubic.SubDivide(startT, endT);
    return AlmostEqualUlps(dst[0].x_, dst[1].x_) && AlmostEqualUlps(dst[1].x_, dst[2].x_) &&
           AlmostEqualUlps(dst[2].x_, dst[3].x_);
}

/**
 * @brief Vertical interval tests used when selecting a winding ray.
 */
inline bool (*const kCurveIsVertical[])(const FloatPoint[], Scalar, double, double) =
    {nullptr, LineIsVertical, QuadIsVertical, ConicIsVertical, CubicIsVertical};

/**
 * @brief Find parameters where the line meets a directed ray.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param ray Directed probe used to count crossings.
 * @param i Receives positions and matching curve parameters.
 */
inline void LineIntersectRay(
    const FloatPoint        a[2],
    [[maybe_unused]] Scalar weight,
    const DLine&            ray,
    Intersections*          i) {
    DLine line;
    line.Set(a);
    i->IntersectRay(line, ray);
}

/**
 * @brief Find parameters where the quadratic meets a directed ray.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param ray Directed probe used to count crossings.
 * @param i Receives positions and matching curve parameters.
 */
inline void QuadIntersectRay(
    const FloatPoint        a[3],
    [[maybe_unused]] Scalar weight,
    const DLine&            ray,
    Intersections*          i) {
    DQuad quad;
    quad.Set(a);
    i->IntersectRay(quad, ray);
}

/**
 * @brief Find parameters where the rational quadratic meets a directed ray.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param ray Directed probe used to count crossings.
 * @param i Receives positions and matching curve parameters.
 */
inline void
ConicIntersectRay(const FloatPoint a[3], Scalar weight, const DLine& ray, Intersections* i) {
    DConic conic;
    conic.Set(a, weight);
    i->IntersectRay(conic, ray);
}

/**
 * @brief Find parameters where the cubic meets a directed ray.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param ray Directed probe used to count crossings.
 * @param i Receives positions and matching curve parameters.
 */
inline void CubicIntersectRay(
    const FloatPoint        a[4],
    [[maybe_unused]] Scalar weight,
    const DLine&            ray,
    Intersections*          i) {
    DCubic cubic;
    cubic.Set(a);
    i->IntersectRay(cubic, ray);
}

/**
 * @brief Ray intersections using normalized input controls.
 */
inline void (*const
                 kCurveIntersectRay[])(const FloatPoint[], Scalar, const DLine&, Intersections*) =
    {nullptr, LineIntersectRay, QuadIntersectRay, ConicIntersectRay, CubicIntersectRay};

/**
 * @brief Find parameters where the line meets a directed ray.
 * @param c Control geometry in path coordinates.
 * @param ray Directed probe used to count crossings.
 * @param i Receives positions and matching curve parameters.
 */
inline void DlineIntersectRay(const DCurve& c, const DLine& ray, Intersections* i) {
    i->IntersectRay(c.line_, ray);
}

/**
 * @brief Find parameters where the quadratic meets a directed ray.
 * @param c Control geometry in path coordinates.
 * @param ray Directed probe used to count crossings.
 * @param i Receives positions and matching curve parameters.
 */
inline void DquadIntersectRay(const DCurve& c, const DLine& ray, Intersections* i) {
    i->IntersectRay(c.quad_, ray);
}

/**
 * @brief Find parameters where the rational quadratic meets a directed ray.
 * @param c Control geometry in path coordinates.
 * @param ray Directed probe used to count crossings.
 * @param i Receives positions and matching curve parameters.
 */
inline void DconicIntersectRay(const DCurve& c, const DLine& ray, Intersections* i) {
    i->IntersectRay(c.conic_, ray);
}

/**
 * @brief Find parameters where the cubic meets a directed ray.
 * @param c Control geometry in path coordinates.
 * @param ray Directed probe used to count crossings.
 * @param i Receives positions and matching curve parameters.
 */
inline void DcubicIntersectRay(const DCurve& c, const DLine& ray, Intersections* i) {
    i->IntersectRay(c.cubic_, ray);
}

/**
 * @brief Ray intersections on a restricted double-precision curve.
 */
inline void (*const kCurveDIntersectRay[])(const DCurve&, const DLine&, Intersections*) =
    {nullptr, DlineIntersectRay, DquadIntersectRay, DconicIntersectRay, DcubicIntersectRay};

/**
 * @brief Solve the line coordinate equation on a fixed axis.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param y Vertical coordinate or scalar component.
 * @param roots Caller storage for distinct real solutions.
 * @return Number of accepted contacts.
 */
inline int
LineInterceptH(const FloatPoint a[2], [[maybe_unused]] Scalar weight, Scalar y, double* roots) {
    if (a[0].y_ == a[1].y_) {
        return false;
    }
    DLine line;
    roots[0] = Intersections::HorizontalIntercept(line.Set(a), y);
    return Between(0, roots[0], 1);
}

/**
 * @brief Solve the line coordinate equation on a fixed axis.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param x Horizontal coordinate or scalar component.
 * @param roots Caller storage for distinct real solutions.
 * @return Number of accepted contacts.
 */
inline int
LineInterceptV(const FloatPoint a[2], [[maybe_unused]] Scalar weight, Scalar x, double* roots) {
    if (a[0].x_ == a[1].x_) {
        return false;
    }
    DLine line;
    roots[0] = Intersections::VerticalIntercept(line.Set(a), x);
    return Between(0, roots[0], 1);
}

/**
 * @brief Solve the quadratic coordinate equation on a fixed axis.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param y Vertical coordinate or scalar component.
 * @param roots Caller storage for distinct real solutions.
 * @return Number of accepted contacts.
 */
inline int
QuadInterceptH(const FloatPoint a[2], [[maybe_unused]] Scalar weight, Scalar y, double* roots) {
    DQuad quad;
    return Intersections::HorizontalIntercept(quad.Set(a), y, roots);
}

/**
 * @brief Solve the quadratic coordinate equation on a fixed axis.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param x Horizontal coordinate or scalar component.
 * @param roots Caller storage for distinct real solutions.
 * @return Number of accepted contacts.
 */
inline int
QuadInterceptV(const FloatPoint a[2], [[maybe_unused]] Scalar weight, Scalar x, double* roots) {
    DQuad quad;
    return Intersections::VerticalIntercept(quad.Set(a), x, roots);
}

/**
 * @brief Solve the rational quadratic coordinate equation on a fixed axis.
 * @param a Source control sequence.
 * @param w Rational weight of the middle control.
 * @param y Vertical coordinate or scalar component.
 * @param roots Caller storage for distinct real solutions.
 * @return Number of accepted contacts.
 */
inline int ConicInterceptH(const FloatPoint a[2], Scalar w, Scalar y, double* roots) {
    DConic conic;
    return Intersections::HorizontalIntercept(conic.Set(a, w), y, roots);
}

/**
 * @brief Solve the rational quadratic coordinate equation on a fixed axis.
 * @param a Source control sequence.
 * @param w Rational weight of the middle control.
 * @param x Horizontal coordinate or scalar component.
 * @param roots Caller storage for distinct real solutions.
 * @return Number of accepted contacts.
 */
inline int ConicInterceptV(const FloatPoint a[2], Scalar w, Scalar x, double* roots) {
    DConic conic;
    return Intersections::VerticalIntercept(conic.Set(a, w), x, roots);
}

/**
 * @brief Solve the cubic coordinate equation on a fixed axis.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param y Vertical coordinate or scalar component.
 * @param roots Caller storage for distinct real solutions.
 * @return Number of accepted contacts.
 */
inline int
CubicInterceptH(const FloatPoint a[3], [[maybe_unused]] Scalar weight, Scalar y, double* roots) {
    DCubic cubic;
    return cubic.Set(a).HorizontalIntersect(y, roots);
}

/**
 * @brief Solve the cubic coordinate equation on a fixed axis.
 * @param a Source control sequence.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param x Horizontal coordinate or scalar component.
 * @param roots Caller storage for distinct real solutions.
 * @return Number of accepted contacts.
 */
inline int
CubicInterceptV(const FloatPoint a[3], [[maybe_unused]] Scalar weight, Scalar x, double* roots) {
    DCubic cubic;
    return cubic.Set(a).VerticalIntersect(x, roots);
}

/**
 * @brief Horizontal and vertical intercept solvers grouped by degree.
 */
inline int (*const kCurveIntercept[])(const FloatPoint[], Scalar, Scalar, double*) = {
    nullptr,
    nullptr,
    LineInterceptH,
    LineInterceptV,
    QuadInterceptH,
    QuadInterceptV,
    ConicInterceptH,
    ConicInterceptV,
    CubicInterceptH,
    CubicInterceptV,
};

}

#endif
