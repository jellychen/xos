/**
 * @file curve.cc
 * @brief Evaluate positions, derivatives and ray contacts by curve degree.
 */

/*
 * Copyright 2015 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "curve.h"
#include "../storage.h"
#include "bounds.h"
#include "rect.h"

namespace XOS::Picasso::Detail::Boolean {

/*
 * this cheats and assumes that the perpendicular to the point is the closest ray to the curve
 * this case (where the line and the curve are nearly coincident) may be the only case that counts
 */

/**
 * @brief Project the candidate onto the nearby curve.
 * @param verb Command selecting the curve degree and storage layout.
 * @param xy Position to test in path coordinates.
 * @param opp Corresponding geometry on the other side of the contact.
 * @return Candidate parameter or a negative value on a miss.
 */
double DCurve::NearPoint(ContourPath::Verb verb, const DoublePoint& xy, const DoublePoint& opp)
    const {
    int    count = GraphVerbToPoints(verb);
    double minX  = cubic_.pts_[0].x_;
    double maxX  = minX;
    for (int index = 1; index <= count; ++index) {
        minX = std::min(minX, cubic_.pts_[index].x_);
        maxX = std::max(maxX, cubic_.pts_[index].x_);
    }
    if (!AlmostBetweenUlps(minX, xy.x_, maxX)) {
        return -1;
    }
    double minY = cubic_.pts_[0].y_;
    double maxY = minY;
    for (int index = 1; index <= count; ++index) {
        minY = std::min(minY, cubic_.pts_[index].y_);
        maxY = std::max(maxY, cubic_.pts_[index].y_);
    }
    if (!AlmostBetweenUlps(minY, xy.y_, maxY)) {
        return -1;
    }
    Intersections i;
    DLine         perp = {
        {xy, {xy.x_ + opp.y_ - xy.y_, xy.y_ + xy.x_ - opp.x_}}
    };
    (*kCurveDIntersectRay[verb])(*this, perp, &i);
    int    minIndex = -1;
    double minDist  = FLT_MAX;
    for (int index = 0; index < i.Used(); ++index) {
        double dist = xy.Distance(i.Pt(index));
        if (minDist > dist) {
            minDist  = dist;
            minIndex = index;
        }
    }
    if (minIndex < 0) {
        return -1;
    }
    double largest = std::max(std::max(maxX, maxY), -std::min(minX, minY));

    /*
     * is distance within ULPS tolerance?
     */
    if (!AlmostEqualUlpsPin(largest, largest + minDist)) {
        return -1;
    }
    return PinT(i[0][minIndex]);
}

/**
 * @brief Record the conic bounds.
 * @param curve Curve participating in the current calculation.
 * @param curveWeight Weight of the rational quadratic control.
 * @param tStart Lower limit of the parameter interval.
 * @param tEnd Upper limit of the parameter interval.
 * @param bounds Axis-aligned limits in path coordinates.
 */
void DCurve::SetConicBounds(
    const FloatPoint curve[3],
    Scalar           curveWeight,
    double           tStart,
    double           tEnd,
    GraphBounds*     bounds) {
    DConic dCurve;
    dCurve.Set(curve, curveWeight);
    DoubleRect dRect;
    dRect.SetBounds(dCurve, conic_, tStart, tEnd);
    bounds->SetLTRB(
        DoubleToScalar(dRect.left_),
        DoubleToScalar(dRect.top_),
        DoubleToScalar(dRect.right_),
        DoubleToScalar(dRect.bottom_));
}

/**
 * @brief Record the cubic bounds.
 * @param curve Curve participating in the current calculation.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param tStart Lower limit of the parameter interval.
 * @param tEnd Upper limit of the parameter interval.
 * @param bounds Axis-aligned limits in path coordinates.
 */
void DCurve::SetCubicBounds(
    const FloatPoint        curve[4],
    [[maybe_unused]] Scalar weight,
    double                  tStart,
    double                  tEnd,
    GraphBounds*            bounds) {
    DCubic dCurve;
    dCurve.Set(curve);
    DoubleRect dRect;
    dRect.SetBounds(dCurve, cubic_, tStart, tEnd);
    bounds->SetLTRB(
        DoubleToScalar(dRect.left_),
        DoubleToScalar(dRect.top_),
        DoubleToScalar(dRect.right_),
        DoubleToScalar(dRect.bottom_));
}

/**
 * @brief Record the quadratic bounds.
 * @param curve Curve participating in the current calculation.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param tStart Lower limit of the parameter interval.
 * @param tEnd Upper limit of the parameter interval.
 * @param bounds Axis-aligned limits in path coordinates.
 */
void DCurve::SetQuadBounds(
    const FloatPoint        curve[3],
    [[maybe_unused]] Scalar weight,
    double                  tStart,
    double                  tEnd,
    GraphBounds*            bounds) {
    DQuad dCurve;
    dCurve.Set(curve);
    DoubleRect dRect;
    dRect.SetBounds(dCurve, quad_, tStart, tEnd);
    bounds->SetLTRB(
        DoubleToScalar(dRect.left_),
        DoubleToScalar(dRect.top_),
        DoubleToScalar(dRect.right_),
        DoubleToScalar(dRect.bottom_));
}

/**
 * @brief Determine the limiting rays of the control polygon.
 * @param verb Command selecting the curve degree and storage layout.
 */
void DCurveSweep::SetCurveHullSweep(ContourPath::Verb verb) {
    ordered_  = true;
    sweep_[0] = curve_[1] - curve_[0];
    if (ContourPath::LINE_VERB == verb) {
        sweep_[1] = sweep_[0];
        is_curve_ = false;
        return;
    }
    sweep_[1] = curve_[2] - curve_[0];

    /*
     * central place for this val-is-small-compared-to-curve check
     */
    double maxVal = 0;
    for (int index = 0; index <= GraphVerbToPoints(verb); ++index) {
        maxVal = std::max(maxVal, std::max(TAbs(curve_[index].x_), TAbs(curve_[index].y_)));
    }
    {
        if (ContourPath::CUBIC_VERB != verb) {
            if (RoughlyZeroWhenComparedTo(sweep_[0].x_, maxVal) &&
                RoughlyZeroWhenComparedTo(sweep_[0].y_, maxVal)) {
                sweep_[0] = sweep_[1];
            }
            goto setIsCurve;
        }
        DoubleVector thirdSweep = curve_[3] - curve_[0];
        if (sweep_[0].x_ == 0 && sweep_[0].y_ == 0) {
            sweep_[0] = sweep_[1];
            sweep_[1] = thirdSweep;
            if (RoughlyZeroWhenComparedTo(sweep_[0].x_, maxVal) &&
                RoughlyZeroWhenComparedTo(sweep_[0].y_, maxVal)) {
                sweep_[0] = sweep_[1];
                curve_[1] = curve_[3];
            }
            goto setIsCurve;
        }
        double s1x3 = sweep_[0].CrossCheck(thirdSweep);
        double s3x2 = thirdSweep.CrossCheck(sweep_[1]);

        /*
         * if third vector is on or between first two vectors
         */
        if (s1x3 * s3x2 >= 0) {
            goto setIsCurve;
        }
        double s2x1 = sweep_[1].CrossCheck(sweep_[0]);

        /*
         * probably such wide sweeps should be artificially subdivided earlier so that never happens
         */

        if (s3x2 * s2x1 < 0) {
            sweep_[0] = sweep_[1];
            ordered_  = false;
        }
        sweep_[1] = thirdSweep;
    }
setIsCurve:
    is_curve_ = sweep_[0].CrossCheck(sweep_[1]) != 0;
}

}
