/**
 * @file quad.cc
 * @brief Evaluate polynomial quadratic curves and solve their coordinate equations.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "quad.h"
#include "../intersection/intersections.h"
#include "../intersection/line-parameters.h"
#include "../storage.h"
#include "arithmetic.h"
#include "conic.h"
#include "cubic.h"
#include "line.h"
#include "rect.h"

namespace XOS::Picasso::Detail::Boolean {

/*
 * from blackpawn.com/texts/pointinpoly
 */

/**
 * @brief Classify the point against all three oriented triangle edges.
 * @param controls Three vertices defining the control triangle.
 * @param test Candidate to compare with the current geometry.
 * @return True when all three side tests admit the point.
 */
static bool PointInTriangle(const DoublePoint controls[3], const DoublePoint& test) {
    DoubleVector v0    = controls[2] - controls[0];
    DoubleVector v1    = controls[1] - controls[0];
    DoubleVector v2    = test - controls[0];
    double       dot00 = v0.Dot(v0);
    double       dot01 = v0.Dot(v1);
    double       dot02 = v0.Dot(v2);
    double       dot11 = v1.Dot(v1);
    double       dot12 = v1.Dot(v2);

    /*
     * Compute barycentric coordinates
     */
    double denom = dot00 * dot11 - dot01 * dot01;
    double u     = dot11 * dot02 - dot01 * dot12;
    double v     = dot00 * dot12 - dot01 * dot02;

    /*
     * Check if point is in triangle
     */
    if (denom >= 0) {
        return u >= 0 && v >= 0 && u + v < denom;
    }
    return u <= 0 && v <= 0 && u + v > denom;
}

/**
 * @brief Check whether the candidate reaches either end of the interval.
 * @param controls Three vertices defining the control triangle.
 * @param test Candidate to compare with the current geometry.
 * @return True when the candidate lies at an endpoint.
 */
static bool MatchesEnd(const DoublePoint controls[3], const DoublePoint& test) {
    return controls[0] == test || controls[2] == test;
}

/*
 * started with at_most_end_pts_in_common from DQuadIntersection.cpp
 */

/*
 * Do a quick reject by rotating all points relative to a line formed by
 * a pair of one quad's points. If the 2nd quad's points
 * are on the line or on the opposite side from the 1st quad's 'odd man', the
 * curves at most intersect at the endpoints.
 */

/*
 * if returning true, check contains true if quad's hull collapsed, making the cubic linear
 *    if returning false, check contains true if the the quad pair have only the end point in common
 */

/**
 * @brief Reject disjoint convex hulls before refining the parameter intervals.
 * @param q2 Second quadratic in the pair.
 * @param isLinear Receives whether the control hull is effectively a line.
 * @return True when further intersection testing is necessary.
 */
bool DQuad::HullIntersects(const DQuad& q2, bool* isLinear) const {
    bool linear = true;
    for (int oddMan = 0; oddMan < point_count_; ++oddMan) {
        const DoublePoint* endPt[2];
        this->OtherPts(oddMan, endPt);
        double origX = endPt[0]->x_;
        double origY = endPt[0]->y_;
        double adj   = endPt[1]->x_ - origX;
        double opp   = endPt[1]->y_ - origY;
        double sign  = (pts_[oddMan].y_ - origY) * adj - (pts_[oddMan].x_ - origX) * opp;
        if (ApproximatelyZero(sign)) {
            continue;
        }
        linear            = false;
        bool foundOutlier = false;
        for (int n = 0; n < point_count_; ++n) {
            double test = (q2[n].y_ - origY) * adj - (q2[n].x_ - origX) * opp;
            if (test * sign > 0 && !PreciselyZero(test)) {
                foundOutlier = true;
                break;
            }
        }
        if (!foundOutlier) {
            return false;
        }
    }
    if (linear && !MatchesEnd(pts_, q2.pts_[0]) && !MatchesEnd(pts_, q2.pts_[2])) {
        /*
         * if the end point of the opposite quad is inside the hull that is nearly a line,
         * then representing the quad as a line may cause the intersection to be missed.
         * Check to see if the endpoint is in the triangle.
         */
        if (PointInTriangle(pts_, q2.pts_[0]) || PointInTriangle(pts_, q2.pts_[2])) {
            linear = false;
        }
    }
    *isLinear = linear;
    return true;
}

/**
 * @brief Reject disjoint convex hulls before refining the parameter intervals.
 * @param conic Rational quadratic controls and weight.
 * @param isLinear Receives whether the control hull is effectively a line.
 * @return True when further intersection testing is necessary.
 */
bool DQuad::HullIntersects(const DConic& conic, bool* isLinear) const {
    return conic.HullIntersects(*this, isLinear);
}

/**
 * @brief Reject disjoint convex hulls before refining the parameter intervals.
 * @param cubic Cubic controls in path order.
 * @param isLinear Receives whether the control hull is effectively a line.
 * @return True when further intersection testing is necessary.
 */
bool DQuad::HullIntersects(const DCubic& cubic, bool* isLinear) const {
    return cubic.HullIntersects(*this, isLinear);
}

/*
 * bit twiddling for finding the off curve index (x&~m is the pair in [0,1,2] excluding oddMan)
 * oddMan    opp   x=oddMan^opp  x=x-oddMan  m=x>>2   x&~m
 *     0       1         1            1         0       1
 *             2         2            2         0       2
 *     1       1         0           -1        -1       0
 *             2         3            2         0       2
 *     2       1         3            1         0       1
 *             2         0           -2        -1       0
 */

/**
 * @brief Select the two controls opposite a chosen triangle vertex.
 * @param oddMan Index of the control to exclude.
 * @param endPt Receives the two remaining controls.
 */
void DQuad::OtherPts(int oddMan, const DoublePoint* endPt[2]) const {
    for (int opp = 1; opp < point_count_; ++opp) {
        /*
         * choose a value not equal to oddMan
         */
        int end = (oddMan ^ opp) - oddMan;

        /*
         * if the value went negative, set it to zero
         */
        end &= ~(end >> 2);
        endPt[opp - 1] = &pts_[end];
    }
}

/**
 * @brief Retain roots within the unit parameter range.
 * @param s First scalar operand.
 * @param realRoots Candidate roots before parameter filtering.
 * @param t Normalized curve parameter.
 * @return Number of accepted parameters.
 */
int DQuad::AddValidTs(double s[], int realRoots, double* t) {
    int foundRoots = 0;
    for (int index = 0; index < realRoots; ++index) {
        double tValue = s[index];
        if (ApproximatelyZeroOrMore(tValue) && ApproximatelyOneOrLess(tValue)) {
            if (ApproximatelyLessThanZero(tValue)) {
                tValue = 0;
            } else if (ApproximatelyGreaterThanOne(tValue)) {
                tValue = 1;
            }
            for (int idx2 = 0; idx2 < foundRoots; ++idx2) {
                if (ApproximatelyEqual(t[idx2], tValue)) {
                    goto nextRoot;
                }
            }
            t[foundRoots++] = tValue;
        }
    nextRoot: {}
    }
    return foundRoots;
}

/*
 * note: caller expects multiple results to be sorted smaller first
 * note: http://en.wikipedia.org/wiki/Loss_of_significance has an interesting
 * analysis of the quadratic equation, suggesting why the following looks at
 * the sign of B -- and further suggesting that the greatest loss of precision
 * is in b squared less two a c
 */

/**
 * @brief Retain distinct roots within the unit parameter interval.
 * @param coefficientA Polynomial coefficient A.
 * @param coefficientB Polynomial coefficient B.
 * @param coefficientC Polynomial coefficient C.
 * @param t Receives the distinct solutions in the requested domain.
 * @return Number of distinct parameters written to the output array.
 */
int DQuad::RootsValidT(double coefficientA, double coefficientB, double coefficientC, double t[2]) {
    double s[2];
    int    realRoots  = RootsReal(coefficientA, coefficientB, coefficientC, s);
    int    foundRoots = AddValidTs(s, realRoots, t);
    return foundRoots;
}

/**
 * @brief Handle a vanishing coefficient before division.
 * @param coefficientB Polynomial coefficient B.
 * @param coefficientC Polynomial coefficient C.
 * @param s Third scalar operand.
 * @return Reduced degree after removing zero coefficients.
 */
static int HandleZero(const double coefficientB, const double coefficientC, double s[2]) {
    if (ApproximatelyZero(coefficientB)) {
        s[0] = 0;
        return coefficientC == 0;
    }
    s[0] = -coefficientC / coefficientB;
    return 1;
}

/*
 * Numeric Solutions (5.6) suggests to solve the quadratic by computing
 *        Q = -1/2(B + sgn(B)Sqrt(B^2 - 4 A C))
 * and using the roots
 *       t1 = Q / A
 *       t2 = C / Q
 */

/*
 * this does not discard real roots <= 0 or >= 1
 */

/**
 * @brief Solve the polynomial over the real numbers.
 * @param coefficientA Polynomial coefficient A.
 * @param coefficientB Polynomial coefficient B.
 * @param coefficientC Polynomial coefficient C.
 * @param s Fourth scalar operand.
 * @return Number of distinct parameters written to the output array.
 */
int DQuad::RootsReal(
    const double coefficientA,
    const double coefficientB,
    const double coefficientC,
    double       s[2]) {
    if (!coefficientA) {
        return HandleZero(coefficientB, coefficientC, s);
    }
    const double p = coefficientB / (2 * coefficientA);
    const double q = coefficientC / coefficientA;
    if (ApproximatelyZero(coefficientA) &&
        (ApproximatelyZeroInverse(p) || ApproximatelyZeroInverse(q))) {
        return HandleZero(coefficientB, coefficientC, s);
    }

    /*
     * normal form: x^2 + px + q = 0
     */
    const double p2 = p * p;
    if (!AlmostDequalUlps(p2, q) && p2 < q) {
        return 0;
    }
    double sqrtDiscriminant = 0;
    if (p2 > q) {
        sqrtDiscriminant = sqrt(p2 - q);
    }
    s[0] = sqrtDiscriminant - p;
    s[1] = -sqrtDiscriminant - p;
    return 1 + !AlmostDequalUlps(s[0], s[1]);
}

/**
 * @brief Test whether the geometry is linear.
 * @param startIndex Index of the initial control.
 * @param endIndex Final index of the candidate range.
 * @return True when the geometry is linear.
 */
bool DQuad::IsLinear(int startIndex, int endIndex) const {
    LineParameters lineParameters;
    lineParameters.QuadEndPoints(*this, startIndex, endIndex);
    lineParameters.Normalize();
    double distance = lineParameters.ControlPtDistance(*this);
    double tiniest  = std::min(
        std::min(
            std::min(std::min(std::min(pts_[0].x_, pts_[0].y_), pts_[1].x_), pts_[1].y_),
            pts_[2].x_),
        pts_[2].y_);
    double largest = std::max(
        std::max(
            std::max(std::max(std::max(pts_[0].x_, pts_[0].y_), pts_[1].x_), pts_[1].y_),
            pts_[2].x_),
        pts_[2].y_);
    largest = std::max(largest, -tiniest);
    return ApproximatelyZeroWhenComparedTo(distance, largest);
}

/**
 * @brief Evaluate the tangent in increasing parameter order.
 * @param t Normalized curve parameter.
 * @return Direction in path units.
 */
DoubleVector DQuad::DxdyAtT(double t) const {
    double       a      = t - 1;
    double       b      = 1 - 2 * t;
    double       c      = t;
    DoubleVector result = {
        a * pts_[0].x_ + b * pts_[1].x_ + c * pts_[2].x_,
        a * pts_[0].y_ + b * pts_[1].y_ + c * pts_[2].y_};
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
 * @brief Evaluate the curve at a normalized parameter.
 * @param t Normalized curve parameter.
 * @return Position in path coordinates.
 */
DoublePoint DQuad::PtAtT(double t) const {
    if (0 == t) {
        return pts_[0];
    }
    if (1 == t) {
        return pts_[2];
    }
    double      oneMinusT = 1 - t;
    double      a         = oneMinusT * oneMinusT;
    double      b         = 2 * oneMinusT * t;
    double      c         = t * t;
    DoublePoint result    = {
        a * pts_[0].x_ + b * pts_[1].x_ + c * pts_[2].x_,
        a * pts_[0].y_ + b * pts_[1].y_ + c * pts_[2].y_};
    return result;
}

/**
 * @brief Evaluate one quadratic coordinate in Bernstein form.
 * @param src Source controls in path order.
 * @param t Normalized curve parameter.
 * @return Quadratic coordinate at the supplied parameter.
 */
static double InterpQuadCoords(const double* src, double t) {
    if (0 == t) {
        return src[0];
    }
    if (1 == t) {
        return src[4];
    }
    double ab  = DInterp(src[0], src[2], t);
    double bc  = DInterp(src[2], src[4], t);
    double abc = DInterp(ab, bc, t);
    return abc;
}

/**
 * @brief Check whether horizontal motion reverses inside the interval.
 * @return True when horizontal motion has no internal reversal.
 */
bool DQuad::MonotonicInX() const {
    return Between(pts_[0].x_, pts_[1].x_, pts_[2].x_);
}

/**
 * @brief Check whether vertical motion reverses inside the interval.
 * @return True when vertical motion has no internal reversal.
 */
bool DQuad::MonotonicInY() const {
    return Between(pts_[0].y_, pts_[1].y_, pts_[2].y_);
}

/*
 * Given a quadratic q, t1, and t2, find a small quadratic segment.
 *
 * The new quadratic is defined by A, B, and C, where
 *  A = c[0]*(1 - t1)*(1 - t1) + 2*c[1]*t1*(1 - t1) + c[2]*t1*t1
 *  C = c[3]*(1 - t1)*(1 - t1) + 2*c[2]*t1*(1 - t1) + c[1]*t1*t1
 *
 * To find B, compute the point halfway between t1 and t2:
 *
 * q(at (t1 + t2)/2) == D
 *
 * Next, compute where D must be if we know the value of B:
 *
 * _12 = A/2 + B/2
 * 12_ = B/2 + C/2
 * 123 = A/4 + B/2 + C/4
 *     = D
 *
 * Group the known values on one side:
 *
 * B   = D*2 - A/2 - C/2
 */

/*
 * OPTIMIZE? : special case  t1 = 1 && t2 = 0
 */

/**
 * @brief Restrict the Bézier controls to the requested parameter interval.
 * @param t1 First curve parameter.
 * @param t2 Second curve parameter.
 * @return Restricted curve in the original coordinate space.
 */
DQuad DQuad::SubDivide(double t1, double t2) const {
    if (0 == t1 && 1 == t2) {
        return *this;
    }
    DQuad  dst;
    double ax = dst[0].x_ = InterpQuadCoords(&pts_[0].x_, t1);
    double ay = dst[0].y_ = InterpQuadCoords(&pts_[0].y_, t1);
    double dx             = InterpQuadCoords(&pts_[0].x_, (t1 + t2) / 2);
    double dy             = InterpQuadCoords(&pts_[0].y_, (t1 + t2) / 2);
    double cx = dst[2].x_ = InterpQuadCoords(&pts_[0].x_, t2);
    double cy = dst[2].y_ = InterpQuadCoords(&pts_[0].y_, t2);
    dst[1].x_             = 2 * dx - (ax + cx) / 2;
    dst[1].y_             = 2 * dy - (ay + cy) / 2;
    return dst;
}

/**
 * @brief Reconcile all incident endpoints at the same vertex.
 * @param endIndex Final index of the candidate range.
 * @param dstPt Receives the computed position.
 */
void DQuad::Align(int endIndex, DoublePoint* dstPt) const {
    if (pts_[endIndex].x_ == pts_[1].x_) {
        dstPt->x_ = pts_[endIndex].x_;
    }
    if (pts_[endIndex].y_ == pts_[1].y_) {
        dstPt->y_ = pts_[endIndex].y_;
    }
}

/**
 * @brief Restrict the Bézier controls to the requested parameter interval.
 * @param a Position in path coordinates.
 * @param c Position in path coordinates.
 * @param t1 First curve parameter.
 * @param t2 Second curve parameter.
 * @return Restricted curve in the original coordinate space.
 */
DoublePoint DQuad::SubDivide(const DoublePoint& a, const DoublePoint& c, double t1, double t2)
    const {
    DoublePoint b;
    DQuad       sub = SubDivide(t1, t2);
    DLine       b0  = {
        {a, sub[1] + (a - sub[0])}
    };
    DLine b1 = {
        {c, sub[1] + (c - sub[2])}
    };
    Intersections i;
    i.IntersectRay(b0, b1);
    if (i.Used() == 1 && i[0][0] >= 0 && i[1][0] >= 0) {
        b = i.Pt(0);
    } else {
        return DoublePoint::Mid(b0[1], b1[1]);
    }
    if (t1 == 0 || t2 == 0) {
        Align(0, &b);
    }
    if (t1 == 1 || t2 == 1) {
        Align(2, &b);
    }
    if (AlmostBequalUlps(b.x_, a.x_)) {
        b.x_ = a.x_;
    } else if (AlmostBequalUlps(b.x_, c.x_)) {
        b.x_ = c.x_;
    }
    if (AlmostBequalUlps(b.y_, a.y_)) {
        b.y_ = a.y_;
    } else if (AlmostBequalUlps(b.y_, c.y_)) {
        b.y_ = c.y_;
    }
    return b;
}

/*
 * classic one t subdivision
 */

/**
 * @brief Evaluate one quadratic coordinate in Bernstein form.
 * @param src Source controls in path order.
 * @param dst Caller storage for the resulting controls.
 * @param t Normalized curve parameter.
 */
static void InterpQuadCoords(const double* src, double* dst, double t) {
    double ab = DInterp(src[0], src[2], t);
    double bc = DInterp(src[2], src[4], t);
    dst[0]    = src[0];
    dst[2]    = ab;
    dst[4]    = DInterp(ab, bc, t);
    dst[6]    = bc;
    dst[8]    = src[4];
}

/**
 * @brief Split the control polygon at an interior parameter.
 * @param t Normalized curve parameter.
 * @return Adjacent fragments sharing the split point.
 */
DQuadPair DQuad::ChopAt(double t) const {
    DQuadPair dst;
    InterpQuadCoords(&pts_[0].x_, &dst.pts_[0].x_, t);
    InterpQuadCoords(&pts_[0].y_, &dst.pts_[0].y_, t);
    return dst;
}

/**
 * @brief Reject ratios outside the open unit interval before subdivision.
 * @param numer Numerator.
 * @param denom Denominator.
 * @param ratio Receives the quotient only when strictly between zero and one.
 * @return One if the quotient was written, zero for an inadmissible ratio.
 */
static int ValidUnitDivide(double numer, double denom, double* ratio) {
    if (numer < 0) {
        numer = -numer;
        denom = -denom;
    }
    if (denom == 0 || numer == 0 || numer >= denom) {
        return 0;
    }
    double r = numer / denom;

    /*
     * catch underflow if numer <<<< denom
     */
    if (r == 0) {
        return 0;
    }
    *ratio = r;
    return 1;
}

/*
 * Quad'(t) = At + B, where
 * A = 2(a - 2b + c)
 * B = 2(b - a)
 * Solve for t, only if it fits between 0 < t < 1
 */

/**
 * @brief Solve for a vanishing derivative along the selected coordinate.
 * @param src Source controls in path order.
 * @param tValue Destination for the accepted parameter.
 * @return Number of distinct parameters written to the output array.
 */
int DQuad::FindExtrema(const double src[], double tValue[1]) {
    /*
     * At + B == 0
     *         t = -B / A
     */
    double a = src[0];
    double b = src[2];
    double c = src[4];
    return ValidUnitDivide(a - b, a - b - b + c, tValue);
}

/*
 * Parameterization form, given A*t*t + 2*B*t*(1-t) + C*(1-t)*(1-t)
 *
 * a = A - 2*B +   C
 * b =     2*B - 2*C
 * c =             C
 */

/**
 * @brief Compute the implicit line coefficients from two controls.
 * @param quad Quadratic controls in path order.
 * @param a Second scalar operand.
 * @param b Third scalar operand.
 * @param c Fourth scalar operand.
 */
void DQuad::SetABC(const double* quad, double* a, double* b, double* c) {
    *a = quad[0];
    *b = 2 * quad[2];
    *c = quad[4];
    *b -= *c;
    *a -= *b;
    *b -= *c;
}

/**
 * @brief Solve for contacts between this curve and a directed line.
 * @param i Receives positions and matching curve parameters.
 * @param line Directed line used for projection or intersection.
 * @return Number of accepted contacts.
 */
int TQuad::IntersectRay(Intersections* i, const DLine& line) const {
    return i->IntersectRay(quad_, line);
}

/**
 * @brief Reject disjoint convex hulls before refining the parameter intervals.
 * @param conic Rational quadratic controls and weight.
 * @param isLinear Receives whether the control hull is effectively a line.
 * @return True when further intersection testing is necessary.
 */
bool TQuad::HullIntersects(const DConic& conic, bool* isLinear) const {
    return conic.HullIntersects(quad_, isLinear);
}

/**
 * @brief Reject disjoint convex hulls before refining the parameter intervals.
 * @param cubic Cubic controls in path order.
 * @param isLinear Receives whether the control hull is effectively a line.
 * @return True when further intersection testing is necessary.
 */
bool TQuad::HullIntersects(const DCubic& cubic, bool* isLinear) const {
    return cubic.HullIntersects(quad_, isLinear);
}

/**
 * @brief Compute an enclosure from the supplied geometry.
 * @param rect Rectangle in path coordinates.
 */
void TQuad::SetBounds(DoubleRect* rect) const {
    rect->SetBounds(quad_);
}

}
