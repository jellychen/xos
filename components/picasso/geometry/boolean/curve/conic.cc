/**
 * @file conic.cc
 * @brief Evaluate and restrict weighted quadratic Bézier curves.
 */

/*
 * Copyright 2015 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "conic.h"
#include "../intersection/intersections.h"
#include "../storage.h"
#include "arithmetic.h"
#include "cubic.h"
#include "quad.h"
#include "rect.h"

namespace XOS::Picasso::Detail::Boolean {

struct DLine;

/*
 * cribbed from the float version in Geometry.cpp
 */

/**
 * @brief Form the coefficients of the rational derivative.
 * @param src Source controls in path order.
 * @param w Rational weight of the middle control.
 * @param coeff Polynomial coefficients in evaluation order.
 */
static void ConicDerivCoeff(const double src[], Scalar w, double coeff[3]) {
    const double delta20 = src[4] - src[0];
    const double delta10 = src[2] - src[0];
    const double wP10    = w * delta10;
    coeff[0]             = w * delta20 - delta20;
    coeff[1]             = delta20 - 2 * wP10;
    coeff[2]             = wP10;
}

/**
 * @brief Evaluate the numerator of the rational tangent.
 * @param coord Coordinate selected for projection.
 * @param w Rational weight of the middle control.
 * @param t Normalized curve parameter.
 * @return Signed derivative numerator.
 */
static double ConicEvalTan(const double coord[], Scalar w, double t) {
    double coeff[3];
    ConicDerivCoeff(coord, w, coeff);
    return t * (t * coeff[0] + coeff[1]) + coeff[2];
}

/**
 * @brief Solve for a vanishing derivative along the selected coordinate.
 * @param src Source controls in path order.
 * @param w Rational weight of the middle control.
 * @param t Receives the distinct solutions in the requested domain.
 * @return Number of distinct parameters written to the output array.
 */
int DConic::FindExtrema(const double src[], Scalar w, double t[1]) {
    double coeff[3];
    ConicDerivCoeff(src, w, coeff);
    double tValues[2];
    int    roots = DQuad::RootsValidT(coeff[0], coeff[1], coeff[2], tValues);

    /*
     * In extreme cases, the number of roots returned can be 2. Pathops
     * will fail later on, so there's no advantage to plumbing in an error
     */
    if (1 == roots) {
        t[0] = tValues[0];
        return 1;
    }
    return 0;
}

/**
 * @brief Evaluate the tangent in increasing parameter order.
 * @param t Normalized curve parameter.
 * @return Direction in path units.
 */
DoubleVector DConic::DxdyAtT(double t) const {
    DoubleVector result = {
        ConicEvalTan(&pts_[0].x_, weight_, t), ConicEvalTan(&pts_[0].y_, weight_, t)};
    if (result.x_ == 0 && result.y_ == 0) {
        if (ZeroOrOne(t)) {
            result = pts_[2] - pts_[0];
        } else {
            /*
             * incomplete
             */
        }
    }
    return result;
}

/**
 * @brief Evaluate the weighted coordinate polynomial.
 * @param src Source controls in path order.
 * @param w Rational weight of the middle control.
 * @param t Normalized curve parameter.
 * @return Weighted coordinate at this parameter.
 */
static double ConicEvalNumerator(const double src[], Scalar w, double t) {
    double src2w        = src[2] * w;
    double coefficientC = src[0];
    double coefficientA = src[4] - 2 * src2w + coefficientC;
    double coefficientB = 2 * (src2w - coefficientC);
    return (coefficientA * t + coefficientB) * t + coefficientC;
}

/**
 * @brief Evaluate the homogeneous weight polynomial.
 * @param w Rational weight of the middle control.
 * @param t Normalized curve parameter.
 * @return Homogeneous weight at this parameter.
 */
static double ConicEvalDenominator(Scalar w, double t) {
    double coefficientB = 2 * (w - 1);
    double coefficientC = 1;
    double coefficientA = -coefficientB;
    return (coefficientA * t + coefficientB) * t + coefficientC;
}

/**
 * @brief Reject disjoint convex hulls before refining the parameter intervals.
 * @param cubic Cubic controls in path order.
 * @param isLinear Receives whether the control hull is effectively a line.
 * @return True when further intersection testing is necessary.
 */
bool DConic::HullIntersects(const DCubic& cubic, bool* isLinear) const {
    return cubic.HullIntersects(*this, isLinear);
}

/**
 * @brief Evaluate the curve at a normalized parameter.
 * @param t Normalized curve parameter.
 * @return Position in path coordinates.
 */
DoublePoint DConic::PtAtT(double t) const {
    if (t == 0) {
        return pts_[0];
    }
    if (t == 1) {
        return pts_[2];
    }
    double      denominator = ConicEvalDenominator(weight_, t);
    DoublePoint result      = {
        IeeeDivide(ConicEvalNumerator(&pts_[0].x_, weight_, t), denominator),
        IeeeDivide(ConicEvalNumerator(&pts_[0].y_, weight_, t), denominator)};
    return result;
}

/*
 * see quad subdivide for point rationale
 */

/*
 * w rationale : the mid point between t1 and t2 could be determined from the computed a/b/c
 *    values if the computed w was known. Since we know the mid point at (t1+t2)/2, we'll assume
 *    that it is the same as the point on the new curve t==(0+1)/2.
 *
 *     d / dz == conic_poly(dst, unknownW, .5) / conic_weight(unknownW, .5);
 *
 *     conic_poly(dst, unknownW, .5)
 *                   =   a / 4 + (b * unknownW) / 2 + c / 4
 *                   =  (a + c) / 4 + (bx * unknownW) / 2
 *
 *     conic_weight(unknownW, .5)
 *                   =   unknownW / 2 + 1 / 2
 *
 *     d / dz                  == ((a + c) / 2 + b * unknownW) / (unknownW + 1)
 *     d / dz * (unknownW + 1) ==  (a + c) / 2 + b * unknownW
 *               unknownW       = ((a + c) / 2 - d / dz) / (d / dz - b)
 *
 *     Thus, w is the ratio of the distance from the mid of end points to the on-curve point, and
 * the distance of the on-curve point to the control point.
 */

/**
 * @brief Restrict the Bézier controls to the requested parameter interval.
 * @param t1 First curve parameter.
 * @param t2 Second curve parameter.
 * @return Restricted curve in the original coordinate space.
 */
DConic DConic::SubDivide(double t1, double t2) const {
    double ax, ay, az;
    if (t1 == 0) {
        ax = pts_[0].x_;
        ay = pts_[0].y_;
        az = 1;
    } else if (t1 != 1) {
        ax = ConicEvalNumerator(&pts_[0].x_, weight_, t1);
        ay = ConicEvalNumerator(&pts_[0].y_, weight_, t1);
        az = ConicEvalDenominator(weight_, t1);
    } else {
        ax = pts_[2].x_;
        ay = pts_[2].y_;
        az = 1;
    }
    double midT = (t1 + t2) / 2;
    double dx   = ConicEvalNumerator(&pts_[0].x_, weight_, midT);
    double dy   = ConicEvalNumerator(&pts_[0].y_, weight_, midT);
    double dz   = ConicEvalDenominator(weight_, midT);
    double cx, cy, cz;
    if (t2 == 1) {
        cx = pts_[2].x_;
        cy = pts_[2].y_;
        cz = 1;
    } else if (t2 != 0) {
        cx = ConicEvalNumerator(&pts_[0].x_, weight_, t2);
        cy = ConicEvalNumerator(&pts_[0].y_, weight_, t2);
        cz = ConicEvalDenominator(weight_, t2);
    } else {
        cx = pts_[0].x_;
        cy = pts_[0].y_;
        cz = 1;
    }
    double bx = 2 * dx - (ax + cx) / 2;
    double by = 2 * dy - (ay + cy) / 2;
    double bz = 2 * dz - (az + cz) / 2;
    if (!bz) {
        /*
         * if bz is 0, weight is 0, control point has no effect: any value will do
         */
        bz = 1;
    }
    DConic dst = {
        {{{ax / az, ay / az}, {bx / bz, by / bz}, {cx / cz, cy / cz}}},
        DoubleToScalar(bz / sqrt(az * cz))};
    return dst;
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
DoublePoint DConic::SubDivide(
    [[maybe_unused]] const DoublePoint& a,
    [[maybe_unused]] const DoublePoint& c,
    double                              t1,
    double                              t2,
    Scalar*                             weight) const {
    DConic chopped = this->SubDivide(t1, t2);
    *weight        = chopped.weight_;
    return chopped[1];
}

/**
 * @brief Solve for contacts between this curve and a directed line.
 * @param i Receives positions and matching curve parameters.
 * @param line Directed line used for projection or intersection.
 * @return Number of accepted contacts.
 */
int TConic::IntersectRay(Intersections* i, const DLine& line) const {
    return i->IntersectRay(conic_, line);
}

/**
 * @brief Reject disjoint convex hulls before refining the parameter intervals.
 * @param quad Quadratic controls in path order.
 * @param isLinear Receives whether the control hull is effectively a line.
 * @return True when further intersection testing is necessary.
 */
bool TConic::HullIntersects(const DQuad& quad, bool* isLinear) const {
    return quad.HullIntersects(conic_, isLinear);
}

/**
 * @brief Reject disjoint convex hulls before refining the parameter intervals.
 * @param cubic Cubic controls in path order.
 * @param isLinear Receives whether the control hull is effectively a line.
 * @return True when further intersection testing is necessary.
 */
bool TConic::HullIntersects(const DCubic& cubic, bool* isLinear) const {
    return cubic.HullIntersects(conic_, isLinear);
}

/**
 * @brief Compute an enclosure from the supplied geometry.
 * @param rect Rectangle in path coordinates.
 */
void TConic::SetBounds(DoubleRect* rect) const {
    rect->SetBounds(conic_);
}

}
