/**
 * @file cubic.cc
 * @brief Evaluate cubic Bézier curves and isolate their critical parameters.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "cubic.h"
#include "../intersection/intersections.h"
#include "../intersection/line-parameters.h"
#include "../storage.h"
#include "arithmetic.h"
#include "conic.h"
#include "quad.h"
#include "rect.h"

namespace XOS::Picasso::Detail::Boolean {

struct DLine;
const int DCubic::precision_unit_ = 256;

/**
 * @brief Reconcile all incident endpoints at the same vertex.
 * @param endIndex Final index of the candidate range.
 * @param ctrlIndex Index of the interior control.
 * @param dstPt Receives the computed position.
 */
void DCubic::Align(int endIndex, int ctrlIndex, DoublePoint* dstPt) const {
    if (pts_[endIndex].x_ == pts_[ctrlIndex].x_) {
        dstPt->x_ = pts_[endIndex].x_;
    }
    if (pts_[endIndex].y_ == pts_[ctrlIndex].y_) {
        dstPt->y_ = pts_[endIndex].y_;
    }
}

/*
 * give up when changing t no longer moves point
 * also, copy point rather than recompute it when it does change
 */

/**
 * @brief Refine a bracket on the curve by successive bisection.
 * @param min Lower bound for the active range.
 * @param max Upper bound for the active range.
 * @param axisIntercept Fixed coordinate of the intersecting axis-aligned line.
 * @param xAxis Whether the horizontal coordinate is selected.
 * @return Refined parameter within the search bracket.
 */
double DCubic::BinarySearch(double min, double max, double axisIntercept, SearchAxis xAxis) const {
    double      t        = (min + max) / 2;
    double      step     = (t - min) / 2;
    DoublePoint cubicAtT = PtAtT(t);
    double      calcPos  = (&cubicAtT.x_)[xAxis];
    double      calcDist = calcPos - axisIntercept;
    do {
        double      priorT = std::max(min, t - step);
        DoublePoint lessPt = PtAtT(priorT);
        if (ApproximatelyEqualHalf(lessPt.x_, cubicAtT.x_) &&
            ApproximatelyEqualHalf(lessPt.y_, cubicAtT.y_)) {
            /*
             * binary search found no point at this axis intercept
             */
            return -1;
        }
        double lessDist = (&lessPt.x_)[xAxis] - axisIntercept;
        double lastStep = step;
        step /= 2;
        if (calcDist > 0 ? calcDist > lessDist : calcDist < lessDist) {
            t = priorT;
        } else {
            double nextT = t + lastStep;
            if (nextT > max) {
                return -1;
            }
            DoublePoint morePt = PtAtT(nextT);
            if (ApproximatelyEqualHalf(morePt.x_, cubicAtT.x_) &&
                ApproximatelyEqualHalf(morePt.y_, cubicAtT.y_)) {
                /*
                 * binary search found no point at this axis intercept
                 */
                return -1;
            }
            double moreDist = (&morePt.x_)[xAxis] - axisIntercept;
            if (calcDist > 0 ? calcDist <= moreDist : calcDist >= moreDist) {
                continue;
            }
            t = nextT;
        }
        DoublePoint testAtT = PtAtT(t);
        cubicAtT            = testAtT;
        calcPos             = (&cubicAtT.x_)[xAxis];
        calcDist            = calcPos - axisIntercept;
    } while (!ApproximatelyEqual(calcPos, axisIntercept));
    return t;
}

/*
 * get the rough scale of the cubic; used to determine if curvature is extreme
 */

/**
 * @brief Estimate the precision supported by the scale of the control hull.
 * @return Distance tolerance scaled by the control extent.
 */
double DCubic::CalcPrecision() const {
    return ((pts_[1] - pts_[0]).Length() + (pts_[2] - pts_[1]).Length() +
            (pts_[3] - pts_[2]).Length()) /
           precision_unit_;
}

/*
 * classic one t subdivision
 */

/**
 * @brief Evaluate one cubic coordinate in Bernstein form.
 * @param src Source controls in path order.
 * @param dst Caller storage for the resulting controls.
 * @param t Normalized curve parameter.
 */
static void InterpCubicCoords(const double* src, double* dst, double t) {
    double ab   = DInterp(src[0], src[2], t);
    double bc   = DInterp(src[2], src[4], t);
    double cd   = DInterp(src[4], src[6], t);
    double abc  = DInterp(ab, bc, t);
    double bcd  = DInterp(bc, cd, t);
    double abcd = DInterp(abc, bcd, t);
    dst[0]      = src[0];
    dst[2]      = ab;
    dst[4]      = abc;
    dst[6]      = abcd;
    dst[8]      = bcd;
    dst[10]     = cd;
    dst[12]     = src[6];
}

/**
 * @brief Split the control polygon at an interior parameter.
 * @param t Normalized curve parameter.
 * @return Adjacent fragments sharing the split point.
 */
DCubicPair DCubic::ChopAt(double t) const {
    DCubicPair dst;
    if (t == 0.5) {
        dst.pts_[0]    = pts_[0];
        dst.pts_[1].x_ = (pts_[0].x_ + pts_[1].x_) / 2;
        dst.pts_[1].y_ = (pts_[0].y_ + pts_[1].y_) / 2;
        dst.pts_[2].x_ = (pts_[0].x_ + 2 * pts_[1].x_ + pts_[2].x_) / 4;
        dst.pts_[2].y_ = (pts_[0].y_ + 2 * pts_[1].y_ + pts_[2].y_) / 4;
        dst.pts_[3].x_ = (pts_[0].x_ + 3 * (pts_[1].x_ + pts_[2].x_) + pts_[3].x_) / 8;
        dst.pts_[3].y_ = (pts_[0].y_ + 3 * (pts_[1].y_ + pts_[2].y_) + pts_[3].y_) / 8;
        dst.pts_[4].x_ = (pts_[1].x_ + 2 * pts_[2].x_ + pts_[3].x_) / 4;
        dst.pts_[4].y_ = (pts_[1].y_ + 2 * pts_[2].y_ + pts_[3].y_) / 4;
        dst.pts_[5].x_ = (pts_[2].x_ + pts_[3].x_) / 2;
        dst.pts_[5].y_ = (pts_[2].y_ + pts_[3].y_) / 2;
        dst.pts_[6]    = pts_[3];
        return dst;
    }
    InterpCubicCoords(&pts_[0].x_, &dst.pts_[0].x_, t);
    InterpCubicCoords(&pts_[0].y_, &dst.pts_[0].y_, t);
    return dst;
}

/**
 * @brief Convert Bernstein controls to power basis coefficients.
 * @param src Source controls in path order.
 * @param coefficientA Polynomial coefficient A.
 * @param coefficientB Polynomial coefficient B.
 * @param coefficientC Polynomial coefficient C.
 * @param coefficientD Polynomial coefficient D.
 */
void DCubic::Coefficients(
    const double* src,
    double*       coefficientA,
    double*       coefficientB,
    double*       coefficientC,
    double*       coefficientD) {
    *coefficientA = src[6];
    *coefficientB = src[4] * 3;
    *coefficientC = src[2] * 3;
    *coefficientD = src[0];
    *coefficientA -= *coefficientD - *coefficientC + *coefficientB;
    *coefficientB += 3 * *coefficientD - 2 * *coefficientC;
    *coefficientC -= 3 * *coefficientD;
}

/**
 * @brief Test whether either coordinate stays between its endpoint values.
 * @return True when one axis has no extrema beyond its endpoint range.
 */
bool DCubic::EndsAreExtremaInXOrY() const {
    return (Between(pts_[0].x_, pts_[1].x_, pts_[3].x_) &&
            Between(pts_[0].x_, pts_[2].x_, pts_[3].x_)) ||
           (Between(pts_[0].y_, pts_[1].y_, pts_[3].y_) &&
            Between(pts_[0].y_, pts_[2].y_, pts_[3].y_));
}

/*
 * Do a quick reject by rotating all points relative to a line formed by
 * a pair of one cubic's points. If the 2nd cubic's points
 * are on the line or on the opposite side from the 1st cubic's 'odd man', the
 * curves at most intersect at the endpoints.
 */

/*
 * if returning true, check contains true if cubic's hull collapsed, making the cubic linear
 *    if returning false, check contains true if the the cubic pair have only the end point in
 * common
 */

/**
 * @brief Reject disjoint convex hulls before refining the parameter intervals.
 * @param pts Control points in path order.
 * @param ptCount Number of controls including endpoints.
 * @param isLinear Receives whether the control hull is effectively a line.
 * @return True when further intersection testing is necessary.
 */
bool DCubic::HullIntersects(const DoublePoint* pts, int ptCount, bool* isLinear) const {
    bool               linear = true;
    char               hullOrder[4];
    int                hullCount = ConvexHull(hullOrder);
    int                end1      = hullOrder[0];
    int                hullIndex = 0;
    const DoublePoint* endPt[2];
    endPt[0] = &pts_[end1];
    do {
        hullIndex         = (hullIndex + 1) % hullCount;
        int end2          = hullOrder[hullIndex];
        endPt[1]          = &pts_[end2];
        double origX      = endPt[0]->x_;
        double origY      = endPt[0]->y_;
        double adj        = endPt[1]->x_ - origX;
        double opp        = endPt[1]->y_ - origY;
        int    oddManMask = OtherTwo(end1, end2);
        int    oddMan     = end1 ^ oddManMask;
        double sign       = (pts_[oddMan].y_ - origY) * adj - (pts_[oddMan].x_ - origX) * opp;
        int    oddMan2    = end2 ^ oddManMask;
        double sign2      = (pts_[oddMan2].y_ - origY) * adj - (pts_[oddMan2].x_ - origX) * opp;
        if (sign * sign2 < 0) {
            continue;
        }
        if (ApproximatelyZero(sign)) {
            sign = sign2;
            if (ApproximatelyZero(sign)) {
                continue;
            }
        }
        linear            = false;
        bool foundOutlier = false;
        for (int n = 0; n < ptCount; ++n) {
            double test = (pts[n].y_ - origY) * adj - (pts[n].x_ - origX) * opp;
            if (test * sign > 0 && !PreciselyZero(test)) {
                foundOutlier = true;
                break;
            }
        }
        if (!foundOutlier) {
            return false;
        }
        endPt[0] = endPt[1];
        end1     = end2;
    } while (hullIndex);
    *isLinear = linear;
    return true;
}

/**
 * @brief Reject disjoint convex hulls before refining the parameter intervals.
 * @param c2 Second curve in the contact pair.
 * @param isLinear Receives whether the control hull is effectively a line.
 * @return True when further intersection testing is necessary.
 */
bool DCubic::HullIntersects(const DCubic& c2, bool* isLinear) const {
    return HullIntersects(c2.pts_, DCubic::point_count_, isLinear);
}

/**
 * @brief Reject disjoint convex hulls before refining the parameter intervals.
 * @param quad Quadratic controls in path order.
 * @param isLinear Receives whether the control hull is effectively a line.
 * @return True when further intersection testing is necessary.
 */
bool DCubic::HullIntersects(const DQuad& quad, bool* isLinear) const {
    return HullIntersects(quad.pts_, DQuad::point_count_, isLinear);
}

/**
 * @brief Reject disjoint convex hulls before refining the parameter intervals.
 * @param conic Rational quadratic controls and weight.
 * @param isLinear Receives whether the control hull is effectively a line.
 * @return True when further intersection testing is necessary.
 */
bool DCubic::HullIntersects(const DConic& conic, bool* isLinear) const {
    return HullIntersects(conic.pts_, isLinear);
}

/**
 * @brief Test whether the geometry is linear.
 * @param startIndex Index of the initial control.
 * @param endIndex Final index of the candidate range.
 * @return True when the geometry is linear.
 */
bool DCubic::IsLinear(int startIndex, int endIndex) const {
    if (pts_[0].ApproximatelyDEqual(pts_[3])) {
        return ((const DQuad*)this)->IsLinear(0, 2);
    }
    LineParameters lineParameters;
    lineParameters.CubicEndPoints(*this, startIndex, endIndex);
    lineParameters.Normalize();
    double tiniest = std::min(
        std::min(
            std::min(
                std::min(
                    std::min(std::min(std::min(pts_[0].x_, pts_[0].y_), pts_[1].x_), pts_[1].y_),
                    pts_[2].x_),
                pts_[2].y_),
            pts_[3].x_),
        pts_[3].y_);
    double largest = std::max(
        std::max(
            std::max(
                std::max(
                    std::max(std::max(std::max(pts_[0].x_, pts_[0].y_), pts_[1].x_), pts_[1].y_),
                    pts_[2].x_),
                pts_[2].y_),
            pts_[3].x_),
        pts_[3].y_);
    largest         = std::max(largest, -tiniest);
    double distance = lineParameters.ControlPtDistance(*this, 1);
    if (!ApproximatelyZeroWhenComparedTo(distance, largest)) {
        return false;
    }
    distance = lineParameters.ControlPtDistance(*this, 2);
    return ApproximatelyZeroWhenComparedTo(distance, largest);
}

/*
 * from http://www.cs.sunysb.edu/~qin/courses/geometry/4.pdf
 * c(t)  = a(1-t)^3 + 3bt(1-t)^2 + 3c(1-t)t^2 + dt^3
 * c'(t) = -3a(1-t)^2 + 3b((1-t)^2 - 2t(1-t)) + 3c(2t(1-t) - t^2) + 3dt^2
 * = 3(b-a)(1-t)^2 + 6(c-b)T(1-t) + 3(d-c)t^2
 */

/**
 * @brief Evaluate the derivative of the coordinate polynomial.
 * @param src Source controls in path order.
 * @param t Normalized curve parameter.
 * @return Rate of change per unit parameter.
 */
static double DerivativeAtT(const double* src, double t) {
    double oneMinusT = 1 - t;
    double a         = src[0];
    double b         = src[2];
    double c         = src[4];
    double d         = src[6];
    return 3 * ((b - a) * oneMinusT * oneMinusT + 2 * (c - b) * t * oneMinusT + (d - c) * t * t);
}

/**
 * @brief Collect parameters where a cubic needs separate graph edges.
 * @param pointsPtr Cursor into the source control sequence.
 * @param t Receives the distinct solutions in the requested domain.
 * @return Number of distinct parameters written to the output array.
 */
int DCubic::ComplexBreak(const FloatPoint pointsPtr[4], Scalar* t) {
    DCubic cubic;
    cubic.Set(pointsPtr);
    if (cubic.MonotonicInX() && cubic.MonotonicInY()) {
        return 0;
    }
    double    tt[2], ss[2];
    CubicType cubicType = ClassifyCubic(pointsPtr, tt, ss);
    switch (cubicType) {
    case CubicType::LOOP: {
        const double &td = tt[0], &te = tt[1], &sd = ss[0], &se = ss[1];
        if (RoughlyBetween(0, td, sd) && RoughlyBetween(0, te, se)) {
            t[0] = static_cast<Scalar>((td * se + te * sd) / (2 * sd * se));
            return (int)(t[0] > 0 && t[0] < 1);
        }
    }

        /*
         * fall through if no t value found
         */
        [[fallthrough]];
    case CubicType::SERPENTINE:
    case CubicType::LOCAL_CUSP:
    case CubicType::CUSP_AT_INFINITY: {
        double inflectionTs[2];
        int    infTCount = cubic.FindInflections(inflectionTs);
        double maxCurvature[3];
        int    roots = cubic.FindMaxCurvature(maxCurvature);
        if (infTCount == 2) {
            for (int index = 0; index < roots; ++index) {
                if (Between(inflectionTs[0], maxCurvature[index], inflectionTs[1])) {
                    t[0] = maxCurvature[index];
                    return (int)(t[0] > 0 && t[0] < 1);
                }
            }
        } else {
            int    resultCount = 0;
            double precision   = cubic.CalcPrecision() * 2;
            for (int index = 0; index < roots; ++index) {
                double testT = maxCurvature[index];
                if (0 >= testT || testT >= 1) {
                    continue;
                }

                /*
                 * don't call dxdyAtT since we want (0,0) results
                 */
                DoubleVector dPt = {
                    DerivativeAtT(&cubic.pts_[0].x_, testT),
                    DerivativeAtT(&cubic.pts_[0].y_, testT)};
                double dPtLen = dPt.Length();
                if (dPtLen < precision) {
                    t[resultCount++] = testT;
                }
            }
            if (!resultCount && infTCount == 1) {
                t[0]        = inflectionTs[0];
                resultCount = (int)(t[0] > 0 && t[0] < 1);
            }
            return resultCount;
        }
        break;
    }
    default: break;
    }
    return 0;
}

/**
 * @brief Check whether horizontal motion reverses inside the interval.
 * @return True when horizontal motion has no internal reversal.
 */
bool DCubic::MonotonicInX() const {
    return PreciselyBetween(pts_[0].x_, pts_[1].x_, pts_[3].x_) &&
           PreciselyBetween(pts_[0].x_, pts_[2].x_, pts_[3].x_);
}

/**
 * @brief Check whether vertical motion reverses inside the interval.
 * @return True when vertical motion has no internal reversal.
 */
bool DCubic::MonotonicInY() const {
    return PreciselyBetween(pts_[0].y_, pts_[1].y_, pts_[3].y_) &&
           PreciselyBetween(pts_[0].y_, pts_[2].y_, pts_[3].y_);
}

/**
 * @brief Select the two controls opposite a chosen triangle vertex.
 * @param index Zero-based position in the active range.
 * @param o1Pts Controls of the first source curve.
 */
void DCubic::OtherPts(int index, const DoublePoint* o1Pts[point_count_ - 1]) const {
    int offset = (int)!ToBool(index);
    o1Pts[0]   = &pts_[offset];
    o1Pts[1]   = &pts_[++offset];
    o1Pts[2]   = &pts_[++offset];
}

/**
 * @brief Isolate solutions within the selected parameter bracket.
 * @param extremeTs Parameters at which a coordinate reaches an extremum.
 * @param extrema Output array for interior extrema.
 * @param axisIntercept Fixed coordinate of the intersecting axis-aligned line.
 * @param xAxis Whether the horizontal coordinate is selected.
 * @param validRoots Output array for roots in the unit parameter interval.
 * @return Number of roots found in the requested range.
 */
int DCubic::SearchRoots(
    double     extremeTs[6],
    int        extrema,
    double     axisIntercept,
    SearchAxis xAxis,
    double*    validRoots) const {
    extrema += FindInflections(&extremeTs[extrema]);
    extremeTs[extrema++] = 0;
    extremeTs[extrema]   = 1;

    TQSort(extremeTs, extremeTs + extrema + 1);
    int validCount = 0;
    for (int index = 0; index < extrema;) {
        double min = extremeTs[index];
        double max = extremeTs[++index];
        if (min == max) {
            continue;
        }
        double newT = BinarySearch(min, max, axisIntercept, xAxis);
        if (newT >= 0) {
            if (validCount >= 3) {
                return 0;
            }
            validRoots[validCount++] = newT;
        }
    }
    return validCount;
}

/*
 * cubic roots
 * from Geometry.cpp (and Numeric Solutions, 5.6)
 */

/**
 * @brief Retain distinct roots within the unit parameter interval.
 * @param coefficientA Polynomial coefficient A.
 * @param coefficientB Polynomial coefficient B.
 * @param coefficientC Polynomial coefficient C.
 * @param coefficientD Polynomial coefficient D.
 * @param t Receives the distinct solutions in the requested domain.
 * @return Number of distinct parameters written to the output array.
 */
int DCubic::RootsValidT(
    double coefficientA,
    double coefficientB,
    double coefficientC,
    double coefficientD,
    double t[3]) {
    double s[3];
    int    realRoots  = RootsReal(coefficientA, coefficientB, coefficientC, coefficientD, s);
    int    foundRoots = DQuad::AddValidTs(s, realRoots, t);
    for (int index = 0; index < realRoots; ++index) {
        double tValue = s[index];
        if (!ApproximatelyOneOrLess(tValue) && Between(1, tValue, 1.00005)) {
            for (int idx2 = 0; idx2 < foundRoots; ++idx2) {
                if (ApproximatelyEqual(t[idx2], 1)) {
                    goto nextRoot;
                }
            }

            t[foundRoots++] = 1;
        } else if (!ApproximatelyZeroOrMore(tValue) && Between(-0.00005, tValue, 0)) {
            for (int idx2 = 0; idx2 < foundRoots; ++idx2) {
                if (ApproximatelyEqual(t[idx2], 0)) {
                    goto nextRoot;
                }
            }

            t[foundRoots++] = 0;
        }
    nextRoot:
        continue;
    }
    return foundRoots;
}

/**
 * @brief Solve the polynomial over the real numbers.
 * @param coefficientA Polynomial coefficient A.
 * @param coefficientB Polynomial coefficient B.
 * @param coefficientC Polynomial coefficient C.
 * @param coefficientD Polynomial coefficient D.
 * @param s Fourth scalar operand.
 * @return Number of distinct parameters written to the output array.
 */
int DCubic::RootsReal(
    double coefficientA,
    double coefficientB,
    double coefficientC,
    double coefficientD,
    double s[3]) {
    if (ApproximatelyZero(coefficientA) &&
        ApproximatelyZeroWhenComparedTo(coefficientA, coefficientB) &&
        ApproximatelyZeroWhenComparedTo(coefficientA, coefficientC)

        /*
         * we're just a quadratic
         */
        && ApproximatelyZeroWhenComparedTo(coefficientA, coefficientD)) {
        return DQuad::RootsReal(coefficientB, coefficientC, coefficientD, s);
    }
    if (ApproximatelyZeroWhenComparedTo(coefficientD, coefficientA) &&
        ApproximatelyZeroWhenComparedTo(coefficientD, coefficientB)

        /*
         * 0 is one root
         */
        && ApproximatelyZeroWhenComparedTo(coefficientD, coefficientC)) {
        int num = DQuad::RootsReal(coefficientA, coefficientB, coefficientC, s);
        for (int i = 0; i < num; ++i) {
            if (ApproximatelyZero(s[i])) {
                return num;
            }
        }
        s[num++] = 0;
        return num;
    }

    /*
     * 1 is one root
     */
    if (ApproximatelyZero(coefficientA + coefficientB + coefficientC + coefficientD)) {
        int num = DQuad::RootsReal(coefficientA, coefficientA + coefficientB, -coefficientD, s);
        for (int i = 0; i < num; ++i) {
            if (AlmostDequalUlps(s[i], 1)) {
                return num;
            }
        }
        s[num++] = 1;
        return num;
    }
    double a, b, c;
    {
        double invA = 1 / coefficientA;
        a           = coefficientB * invA;
        b           = coefficientC * invA;
        c           = coefficientD * invA;
    }
    double  a2            = a * a;
    double  coefficientQ  = (a2 - b * 3) / 9;
    double  coefficientR  = (2 * a2 * a - 9 * a * b + 27 * c) / 54;
    double  coefficientR2 = coefficientR * coefficientR;
    double  coefficientQ3 = coefficientQ * coefficientQ * coefficientQ;
    double  discriminant  = coefficientR2 - coefficientQ3;
    double  adiv3         = a / 3;
    double  r;
    double* roots = s;

    /*
     * we have 3 real roots
     */
    if (discriminant < 0) {
        /*
         * the divide/root can, due to finite precisions, be slightly outside of -1...1
         */
        double theta     = acos(TPin(coefficientR / sqrt(coefficientQ3), -1., 1.));
        double neg2RootQ = -2 * sqrt(coefficientQ);
        r                = neg2RootQ * cos(theta / 3) - adiv3;
        *roots++         = r;
        r                = neg2RootQ * cos((theta + 2 * kDoublePI) / 3) - adiv3;
        if (!AlmostDequalUlps(s[0], r)) {
            *roots++ = r;
        }
        r = neg2RootQ * cos((theta - 2 * kDoublePI) / 3) - adiv3;
        if (!AlmostDequalUlps(s[0], r) && (roots - s == 1 || !AlmostDequalUlps(s[1], r))) {
            *roots++ = r;
        }

        /*
         * we have 1 real root
         */
    } else {
        double sqrtR2MinusQ3 = sqrt(discriminant);
        coefficientA         = fabs(coefficientR) + sqrtR2MinusQ3;

        /*
         * cube root
         */
        coefficientA = std::cbrt(coefficientA);
        if (coefficientR > 0) {
            coefficientA = -coefficientA;
        }
        if (coefficientA != 0) {
            coefficientA += coefficientQ / coefficientA;
        }
        r        = coefficientA - adiv3;
        *roots++ = r;
        if (AlmostDequalUlps((double)coefficientR2, (double)coefficientQ3)) {
            r = -coefficientA / 2 - adiv3;
            if (!AlmostDequalUlps(s[0], r)) {
                *roots++ = r;
            }
        }
    }
    return static_cast<int>(roots - s);
}

/*
 * OPTIMIZE? compute t^2, T(1-t), and (1-t)^2 and pass them to another version of derivative at t?
 */

/**
 * @brief Evaluate the tangent in increasing parameter order.
 * @param t Normalized curve parameter.
 * @return Direction in path units.
 */
DoubleVector DCubic::DxdyAtT(double t) const {
    DoubleVector result = {DerivativeAtT(&pts_[0].x_, t), DerivativeAtT(&pts_[0].y_, t)};
    if (result.x_ == 0 && result.y_ == 0) {
        if (t == 0) {
            result = pts_[2] - pts_[0];
        } else if (t == 1) {
            result = pts_[3] - pts_[1];
        } else {
            /*
             * incomplete
             */
        }
        if (result.x_ == 0 && result.y_ == 0 && ZeroOrOne(t)) {
            result = pts_[3] - pts_[0];
        }
    }
    return result;
}

/*
 * OPTIMIZE? share code with formulate_F1DotF2
 * e.g. https://stackoverflow.com/a/35927917
 */

/**
 * @brief Locate parameters where the signed curvature changes sign.
 * @param tValues Destination for the accepted parameters.
 * @return Number of distinct parameters written to the output array.
 */
int DCubic::FindInflections(double tValues[2]) const {
    double coefficientAx = pts_[1].x_ - pts_[0].x_;
    double coefficientAy = pts_[1].y_ - pts_[0].y_;
    double coefficientBx = pts_[2].x_ - 2 * pts_[1].x_ + pts_[0].x_;
    double coefficientBy = pts_[2].y_ - 2 * pts_[1].y_ + pts_[0].y_;
    double coefficientCx = pts_[3].x_ + 3 * (pts_[1].x_ - pts_[2].x_) - pts_[0].x_;
    double coefficientCy = pts_[3].y_ + 3 * (pts_[1].y_ - pts_[2].y_) - pts_[0].y_;
    return DQuad::RootsValidT(
        coefficientBx * coefficientCy - coefficientBy * coefficientCx,
        coefficientAx * coefficientCy - coefficientAy * coefficientCx,
        coefficientAx * coefficientBy - coefficientAy * coefficientBx,
        tValues);
}

/**
 * @brief Form the derivative product used to locate curvature extrema.
 * @param src Source controls in path order.
 * @param coeff Polynomial coefficients in evaluation order.
 */
static void FormulateF1DotF2(const double src[], double coeff[4]) {
    double a = src[2] - src[0];
    double b = src[4] - 2 * src[2] + src[0];
    double c = src[6] + 3 * (src[2] - src[4]) - src[0];
    coeff[0] = c * c;
    coeff[1] = 3 * b * c;
    coeff[2] = 2 * b * b + c * a;
    coeff[3] = a * b;
}

/*
 * DCubic'(t) = At^2 + Bt + C, where
 * A = 3(-a + 3(b - c) + d)
 * B = 6(a - 2b + c)
 * C = 3(b - a)
 * Solve for t, keeping only those that fit between 0 < t < 1
 */

/**
 * @brief Solve for a vanishing derivative along the selected coordinate.
 * @param src Source controls in path order.
 * @param tValues Destination for the accepted parameters.
 * @return Number of distinct parameters written to the output array.
 */
int DCubic::FindExtrema(const double src[], double tValues[2]) {
    /*
     * we divide A,B,C by 3 to simplify
     */
    double a            = src[0];
    double b            = src[2];
    double c            = src[4];
    double d            = src[6];
    double coefficientA = d - a + 3 * (b - c);
    double coefficientB = 2 * (a - b - b + c);
    double coefficientC = b - a;
    return DQuad::RootsValidT(coefficientA, coefficientB, coefficientC, tValues);
}

/*
 * from Geometry.cpp
 *     Looking for F' dot F'' == 0
 *
 *     A = b - a
 *     B = c - 2b + a
 *     C = d - 3c + 3b - a
 *
 *     F' = 3Ct^2 + 6Bt + 3A
 *     F'' = 6Ct + 6B
 *
 *     F' dot F'' -> CCt^3 + 3BCt^2 + (2BB + CA)t + AB
 */

/**
 * @brief Locate stationary points of the squared tangent length.
 * @param tValues Destination for the accepted parameters.
 * @return Number of distinct parameters written to the output array.
 */
int DCubic::FindMaxCurvature(double tValues[]) const {
    double coeffX[4], coeffY[4];
    int    i;
    FormulateF1DotF2(&pts_[0].x_, coeffX);
    FormulateF1DotF2(&pts_[0].y_, coeffY);
    for (i = 0; i < 4; i++) {
        coeffX[i] = coeffX[i] + coeffY[i];
    }
    return RootsValidT(coeffX[0], coeffX[1], coeffX[2], coeffX[3], tValues);
}

/**
 * @brief Evaluate the curve at a normalized parameter.
 * @param t Normalized curve parameter.
 * @return Position in path coordinates.
 */
DoublePoint DCubic::PtAtT(double t) const {
    if (0 == t) {
        return pts_[0];
    }
    if (1 == t) {
        return pts_[3];
    }
    double      oneMinusT        = 1 - t;
    double      oneMinusTSquared = oneMinusT * oneMinusT;
    double      a                = oneMinusTSquared * oneMinusT;
    double      b                = 3 * oneMinusTSquared * t;
    double      t2               = t * t;
    double      c                = 3 * oneMinusT * t2;
    double      d                = t2 * t;
    DoublePoint result           = {
        a * pts_[0].x_ + b * pts_[1].x_ + c * pts_[2].x_ + d * pts_[3].x_,
        a * pts_[0].y_ + b * pts_[1].y_ + c * pts_[2].y_ + d * pts_[3].y_};
    return result;
}

/*
 *  Given a cubic c, t1, and t2, find a small cubic segment.
 *
 *  The new cubic is defined as points A, B, C, and D, where
 *  s1 = 1 - t1
 *  s2 = 1 - t2
 *  A = c[0]*s1*s1*s1 + 3*c[1]*s1*s1*t1 + 3*c[2]*s1*t1*t1 + c[3]*t1*t1*t1
 *  D = c[0]*s2*s2*s2 + 3*c[1]*s2*s2*t2 + 3*c[2]*s2*t2*t2 + c[3]*t2*t2*t2
 *
 *  We don't have B or C. So We define two equations to isolate them.
 *  First, compute two reference T values 1/3 and 2/3 from t1 to t2:
 *
 *  c(at (2*t1 + t2)/3) == E
 *  c(at (t1 + 2*t2)/3) == F
 *
 *  Next, compute where those values must be if we know the values of B and C:
 *
 *  _12   =  A*2/3 + B*1/3
 *  12_   =  A*1/3 + B*2/3
 *  _23   =  B*2/3 + C*1/3
 *  23_   =  B*1/3 + C*2/3
 *  _34   =  C*2/3 + D*1/3
 *  34_   =  C*1/3 + D*2/3
 *  _123  = (A*2/3 + B*1/3)*2/3 + (B*2/3 + C*1/3)*1/3 = A*4/9 + B*4/9 + C*1/9
 *  123_  = (A*1/3 + B*2/3)*1/3 + (B*1/3 + C*2/3)*2/3 = A*1/9 + B*4/9 + C*4/9
 *  _234  = (B*2/3 + C*1/3)*2/3 + (C*2/3 + D*1/3)*1/3 = B*4/9 + C*4/9 + D*1/9
 *  234_  = (B*1/3 + C*2/3)*1/3 + (C*1/3 + D*2/3)*2/3 = B*1/9 + C*4/9 + D*4/9
 *  _1234 = (A*4/9 + B*4/9 + C*1/9)*2/3 + (B*4/9 + C*4/9 + D*1/9)*1/3
 *        =  A*8/27 + B*12/27 + C*6/27 + D*1/27
 *        =  E
 *  1234_ = (A*1/9 + B*4/9 + C*4/9)*1/3 + (B*1/9 + C*4/9 + D*4/9)*2/3
 *        =  A*1/27 + B*6/27 + C*12/27 + D*8/27
 *        =  F
 *  E*27  =  A*8    + B*12   + C*6     + D
 *  F*27  =  A      + B*6    + C*12    + D*8
 *
 * Group the known values on one side:
 *
 *  M       = E*27 - A*8 - D     = B*12 + C* 6
 *  N       = F*27 - A   - D*8   = B* 6 + C*12
 *  M*2 - N = B*18
 *  N*2 - M = C*18
 *  B       = (M*2 - N)/18
 *  C       = (N*2 - M)/18
 */

/**
 * @brief Evaluate one cubic coordinate in Bernstein form.
 * @param src Source controls in path order.
 * @param t Normalized curve parameter.
 * @return Cubic coordinate at the supplied parameter.
 */
static double InterpCubicCoords(const double* src, double t) {
    double ab   = DInterp(src[0], src[2], t);
    double bc   = DInterp(src[2], src[4], t);
    double cd   = DInterp(src[4], src[6], t);
    double abc  = DInterp(ab, bc, t);
    double bcd  = DInterp(bc, cd, t);
    double abcd = DInterp(abc, bcd, t);
    return abcd;
}

/**
 * @brief Restrict the Bézier controls to the requested parameter interval.
 * @param t1 First curve parameter.
 * @param t2 Second curve parameter.
 * @return Restricted curve in the original coordinate space.
 */
DCubic DCubic::SubDivide(double t1, double t2) const {
    if (t1 == 0 || t2 == 1) {
        if (t1 == 0 && t2 == 1) {
            return *this;
        }
        DCubicPair pair = ChopAt(t1 == 0 ? t2 : t1);
        DCubic     dst  = t1 == 0 ? pair.First() : pair.Second();
        return dst;
    }
    DCubic dst;
    double ax = dst[0].x_ = InterpCubicCoords(&pts_[0].x_, t1);
    double ay = dst[0].y_ = InterpCubicCoords(&pts_[0].y_, t1);
    double ex             = InterpCubicCoords(&pts_[0].x_, (t1 * 2 + t2) / 3);
    double ey             = InterpCubicCoords(&pts_[0].y_, (t1 * 2 + t2) / 3);
    double fx             = InterpCubicCoords(&pts_[0].x_, (t1 + t2 * 2) / 3);
    double fy             = InterpCubicCoords(&pts_[0].y_, (t1 + t2 * 2) / 3);
    double dx = dst[3].x_ = InterpCubicCoords(&pts_[0].x_, t2);
    double dy = dst[3].y_ = InterpCubicCoords(&pts_[0].y_, t2);
    double mx             = ex * 27 - ax * 8 - dx;
    double my             = ey * 27 - ay * 8 - dy;
    double nx             = fx * 27 - ax - dx * 8;
    double ny             = fy * 27 - ay - dy * 8;
    dst[1].x_             = (mx * 2 - nx) / 18;
    dst[1].y_             = (my * 2 - ny) / 18;
    dst[2].x_             = (nx * 2 - mx) / 18;
    dst[2].y_             = (ny * 2 - my) / 18;
    return dst;
}

/**
 * @brief Restrict the Bézier controls to the requested parameter interval.
 * @param a Position in path coordinates.
 * @param d Position in path coordinates.
 * @param t1 First curve parameter.
 * @param t2 Second curve parameter.
 * @param dst Caller storage for the resulting controls.
 */
void DCubic::SubDivide(
    const DoublePoint& a,
    const DoublePoint& d,
    double             t1,
    double             t2,
    DoublePoint        dst[2]) const {
    /*
     * this approach assumes that the control points computed directly are accurate enough
     */
    DCubic sub = SubDivide(t1, t2);
    dst[0]     = sub[1] + (a - sub[0]);
    dst[1]     = sub[2] + (d - sub[3]);
    if (t1 == 0 || t2 == 0) {
        Align(0, 1, t1 == 0 ? &dst[0] : &dst[1]);
    }
    if (t1 == 1 || t2 == 1) {
        Align(3, 2, t1 == 1 ? &dst[0] : &dst[1]);
    }
    if (AlmostBequalUlps(dst[0].x_, a.x_)) {
        dst[0].x_ = a.x_;
    }
    if (AlmostBequalUlps(dst[0].y_, a.y_)) {
        dst[0].y_ = a.y_;
    }
    if (AlmostBequalUlps(dst[1].x_, d.x_)) {
        dst[1].x_ = d.x_;
    }
    if (AlmostBequalUlps(dst[1].y_, d.y_)) {
        dst[1].y_ = d.y_;
    }
}

/**
 * @brief Round the control sequence to single precision and check representability.
 * @param pts Control points in path order.
 * @return False if narrowing produced a nonfinite coordinate.
 */
bool DCubic::ToFloatPoints(FloatPoint* pts) const {
    const double* dCubic = &pts_[0].x_;
    Scalar*       cubic  = &pts[0].x_;
    for (int index = 0; index < point_count_ * 2; ++index) {
        cubic[index] = DoubleToScalar(dCubic[index]);
        if (ScalarAbs(cubic[index]) < kFltEpsilonOrderableErr) {
            cubic[index] = 0;
        }
    }
    return IsFinite(&pts->x_, point_count_ * 2);
}

/**
 * @brief Read the minimum vertical coordinate.
 * @param dCurve Double-precision control geometry.
 * @param startT Initial parameter along the source curve.
 * @param endT Terminal parameter along the source curve.
 * @param topPt Uppermost point in path coordinates.
 * @return Minimum vertical coordinate.
 */
double DCubic::Top(const DCubic& dCurve, double startT, double endT, DoublePoint* topPt) const {
    double extremeTs[2];
    double topT  = -1;
    int    roots = DCubic::FindExtrema(&pts_[0].y_, extremeTs);
    for (int index = 0; index < roots; ++index) {
        double      t   = startT + (endT - startT) * extremeTs[index];
        DoublePoint mid = dCurve.PtAtT(t);
        if (topPt->y_ > mid.y_ || (topPt->y_ == mid.y_ && topPt->x_ > mid.x_)) {
            topT   = t;
            *topPt = mid;
        }
    }
    return topT;
}

/**
 * @brief Solve for contacts between this curve and a directed line.
 * @param i Receives positions and matching curve parameters.
 * @param line Directed line used for projection or intersection.
 * @return Number of accepted contacts.
 */
int TCubic::IntersectRay(Intersections* i, const DLine& line) const {
    return i->IntersectRay(cubic_, line);
}

/**
 * @brief Reject disjoint convex hulls before refining the parameter intervals.
 * @param quad Quadratic controls in path order.
 * @param isLinear Receives whether the control hull is effectively a line.
 * @return True when further intersection testing is necessary.
 */
bool TCubic::HullIntersects(const DQuad& quad, bool* isLinear) const {
    return quad.HullIntersects(cubic_, isLinear);
}

/**
 * @brief Reject disjoint convex hulls before refining the parameter intervals.
 * @param conic Rational quadratic controls and weight.
 * @param isLinear Receives whether the control hull is effectively a line.
 * @return True when further intersection testing is necessary.
 */
bool TCubic::HullIntersects(const DConic& conic, bool* isLinear) const {
    return conic.HullIntersects(cubic_, isLinear);
}

/**
 * @brief Compute an enclosure from the supplied geometry.
 * @param rect Rectangle in path coordinates.
 */
void TCubic::SetBounds(DoubleRect* rect) const {
    rect->SetBounds(cubic_);
}

}
