/**
 * @file line.cc
 * @brief Project positions onto finite directed segments.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "line.h"
#include "../storage.h"
#include "arithmetic.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Evaluate the curve at a normalized parameter.
 * @param t Normalized curve parameter.
 * @return Position in path coordinates.
 */
DoublePoint DLine::PtAtT(double t) const {
    if (0 == t) {
        return pts_[0];
    }
    if (1 == t) {
        return pts_[1];
    }
    double      oneMinusT = 1 - t;
    DoublePoint result    = {
        oneMinusT * pts_[0].x_ + t * pts_[1].x_, oneMinusT * pts_[0].y_ + t * pts_[1].y_};
    return result;
}

/**
 * @brief Compute the parameter of an exactly collinear point.
 * @param xy Position to test in path coordinates.
 * @return Segment parameter or a negative value when the point misses.
 */
double DLine::ExactPoint(const DoublePoint& xy) const {
    /*
     * do cheapest test first
     */
    if (xy == pts_[0]) {
        return 0;
    }
    if (xy == pts_[1]) {
        return 1;
    }
    return -1;
}

/**
 * @brief Project the candidate onto the nearby curve.
 * @param xy Position to test in path coordinates.
 * @param unequal Whether the endpoint positions differ.
 * @return Candidate parameter or a negative value on a miss.
 */
double DLine::NearPoint(const DoublePoint& xy, bool* unequal) const {
    if (!AlmostBetweenUlps(pts_[0].x_, xy.x_, pts_[1].x_) ||
        !AlmostBetweenUlps(pts_[0].y_, xy.y_, pts_[1].y_)) {
        return -1;
    }

    /*
     * project a perpendicular ray from the point to the line; find the T on the line
     */

    /*
     * the x/y magnitudes of the line
     */
    DoubleVector len = pts_[1] - pts_[0];

    /*
     * see DLine intersectRay
     */
    double       denom = len.x_ * len.x_ + len.y_ * len.y_;
    DoubleVector ab0   = xy - pts_[0];
    double       numer = len.x_ * ab0.x_ + ab0.y_ * len.y_;
    if (!Between(0, numer, denom)) {
        return -1;
    }
    if (!denom) {
        return 0;
    }
    double      t      = numer / denom;
    DoublePoint realPt = PtAtT(t);

    /*
     * OPTIMIZATION: can we compare against distSq instead ?
     */
    double dist = realPt.Distance(xy);

    /*
     * find the ordinal in the original line with the largest unsigned exponent
     */
    double tiniest = std::min(std::min(std::min(pts_[0].x_, pts_[0].y_), pts_[1].x_), pts_[1].y_);
    double largest = std::max(std::max(std::max(pts_[0].x_, pts_[0].y_), pts_[1].x_), pts_[1].y_);
    largest        = std::max(largest, -tiniest);

    /*
     * is the dist within ULPS tolerance?
     */
    if (!AlmostEqualUlpsPin(largest, largest + dist)) {
        return -1;
    }
    if (unequal) {
        *unequal = (float)largest != (float)(largest + dist);
    }

    /*
     * a looser pin breaks skpwww_lptemp_com_3
     */
    t = PinT(t);

    return t;
}

/**
 * @brief Test whether the candidate is close to the directed ray.
 * @param xy Position to test in path coordinates.
 * @return True when the point projects sufficiently close to the ray.
 */
bool DLine::NearRay(const DoublePoint& xy) const {
    /*
     * project a perpendicular ray from the point to the line; find the T on the line
     */

    /*
     * the x/y magnitudes of the line
     */
    DoubleVector len = pts_[1] - pts_[0];

    /*
     * see DLine intersectRay
     */
    double       denom  = len.x_ * len.x_ + len.y_ * len.y_;
    DoubleVector ab0    = xy - pts_[0];
    double       numer  = len.x_ * ab0.x_ + ab0.y_ * len.y_;
    double       t      = numer / denom;
    DoublePoint  realPt = PtAtT(t);

    /*
     * OPTIMIZATION: can we compare against distSq instead ?
     */
    double dist = realPt.Distance(xy);

    /*
     * find the ordinal in the original line with the largest unsigned exponent
     */
    double tiniest = std::min(std::min(std::min(pts_[0].x_, pts_[0].y_), pts_[1].x_), pts_[1].y_);
    double largest = std::max(std::max(std::max(pts_[0].x_, pts_[0].y_), pts_[1].x_), pts_[1].y_);
    largest        = std::max(largest, -tiniest);

    /*
     * is the dist within ULPS tolerance?
     */
    return RoughlyEqualUlps(largest, largest + dist);
}

/**
 * @brief Test exact incidence on a horizontal segment.
 * @param xy Position to test in path coordinates.
 * @param left Lower horizontal limit in path units.
 * @param right Upper horizontal limit in path units.
 * @param y Vertical coordinate or scalar component.
 * @return Horizontal segment parameter or a negative value on a miss.
 */
double DLine::ExactPointH(const DoublePoint& xy, double left, double right, double y) {
    if (xy.y_ == y) {
        if (xy.x_ == left) {
            return 0;
        }
        if (xy.x_ == right) {
            return 1;
        }
    }
    return -1;
}

/**
 * @brief Test proximity to a horizontal edge within its endpoint bounds.
 * @param xy Position to test in path coordinates.
 * @param left Lower horizontal limit in path units.
 * @param right Upper horizontal limit in path units.
 * @param y Vertical coordinate or scalar component.
 * @return Candidate parameter on the horizontal edge, or a negative value on a miss.
 */
double DLine::NearPointH(const DoublePoint& xy, double left, double right, double y) {
    if (!AlmostBequalUlps(xy.y_, y)) {
        return -1;
    }
    if (!AlmostBetweenUlps(left, xy.x_, right)) {
        return -1;
    }
    double t = (xy.x_ - left) / (right - left);
    t        = PinT(t);

    double       realPtX = (1 - t) * left + t * right;
    DoubleVector distU   = {xy.y_ - y, xy.x_ - realPtX};
    double       distSq  = distU.x_ * distU.x_ + distU.y_ * distU.y_;

    /*
     * OPTIMIZATION: can we compare against distSq instead ?
     */
    double dist    = sqrt(distSq);
    double tiniest = std::min(std::min(y, left), right);
    double largest = std::max(std::max(y, left), right);
    largest        = std::max(largest, -tiniest);

    /*
     * is the dist within ULPS tolerance?
     */
    if (!AlmostEqualUlps(largest, largest + dist)) {
        return -1;
    }
    return t;
}

/**
 * @brief Test exact incidence on a vertical segment.
 * @param xy Position to test in path coordinates.
 * @param top Lower vertical limit in path units.
 * @param bottom Upper vertical limit in path units.
 * @param x Horizontal coordinate or scalar component.
 * @return Vertical segment parameter or a negative value on a miss.
 */
double DLine::ExactPointV(const DoublePoint& xy, double top, double bottom, double x) {
    if (xy.x_ == x) {
        if (xy.y_ == top) {
            return 0;
        }
        if (xy.y_ == bottom) {
            return 1;
        }
    }
    return -1;
}

/**
 * @brief Test proximity to a vertical edge within its endpoint bounds.
 * @param xy Position to test in path coordinates.
 * @param top Lower vertical limit in path units.
 * @param bottom Upper vertical limit in path units.
 * @param x Horizontal coordinate or scalar component.
 * @return Candidate parameter on the vertical edge, or a negative value on a miss.
 */
double DLine::NearPointV(const DoublePoint& xy, double top, double bottom, double x) {
    if (!AlmostBequalUlps(xy.x_, x)) {
        return -1;
    }
    if (!AlmostBetweenUlps(top, xy.y_, bottom)) {
        return -1;
    }
    double t = (xy.y_ - top) / (bottom - top);
    t        = PinT(t);

    double       realPtY = (1 - t) * top + t * bottom;
    DoubleVector distU   = {xy.x_ - x, xy.y_ - realPtY};
    double       distSq  = distU.x_ * distU.x_ + distU.y_ * distU.y_;

    /*
     * OPTIMIZATION: can we compare against distSq instead ?
     */
    double dist    = sqrt(distSq);
    double tiniest = std::min(std::min(x, top), bottom);
    double largest = std::max(std::max(x, top), bottom);
    largest        = std::max(largest, -tiniest);

    /*
     * is the dist within ULPS tolerance?
     */
    if (!AlmostEqualUlps(largest, largest + dist)) {
        return -1;
    }
    return t;
}

}
