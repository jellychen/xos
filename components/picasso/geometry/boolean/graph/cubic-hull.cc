/**
 * @file cubic-hull.cc
 * @brief Convex hull tests for rejecting disjoint cubic fragments.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "../curve/arithmetic.h"
#include "../curve/cubic.h"
#include "../curve/point.h"
#include "../storage.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Change the coordinate frame while retaining relative orientation.
 * @param cubic Cubic controls in path order.
 * @param zero Second scalar operand.
 * @param index Zero-based position in the active range.
 * @param rotPath Controls after rotation to the working coordinate system.
 * @return True when a consistent orientation was found.
 */
static bool Rotate(const DCubic& cubic, int zero, int index, DCubic& rotPath) {
    double dy = cubic[index].y_ - cubic[zero].y_;
    double dx = cubic[index].x_ - cubic[zero].x_;
    if (ApproximatelyZero(dy)) {
        if (ApproximatelyZero(dx)) {
            return false;
        }
        rotPath = cubic;
        if (dy) {
            rotPath[index].y_ = cubic[zero].y_;
            int mask          = OtherTwo(index, zero);
            int side1         = index ^ mask;
            int side2         = zero ^ mask;
            if (ApproximatelyEqual(cubic[side1].y_, cubic[zero].y_)) {
                rotPath[side1].y_ = cubic[zero].y_;
            }
            if (ApproximatelyEqual(cubic[side2].y_, cubic[zero].y_)) {
                rotPath[side2].y_ = cubic[zero].y_;
            }
        }
        return true;
    }
    for (int i = 0; i < 4; ++i) {
        rotPath[i].x_ = cubic[i].x_ * dx + cubic[i].y_ * dy;
        rotPath[i].y_ = cubic[i].y_ * dx - cubic[i].x_ * dy;
    }
    return true;
}

/*
 * Returns 0 if negative, 1 if zero, 2 if positive
 */

/**
 * @brief Determine orientation relative to the directed reference.
 * @param x Horizontal coordinate or scalar component.
 * @return Signed side relative to the reference.
 */
static int Side(double x) {
    return (x > 0) + (x >= 0);
}

/*
 * Given a cubic, find the convex hull described by the end and control points.
 *    The hull may have 3 or 4 points. Cubics that degenerate into a point or line
 *    are not considered.
 *
 *    The hull is computed by assuming that three points, if unique and non-linear,
 *    form a triangle. The fourth point may replace one of the first three, may be
 *    discarded if in the triangle or on an edge, or may be inserted between any of
 *    the three to form a convex quadralateral.
 *
 *    The indices returned in order describe the convex hull.
 */

/**
 * @brief Enumerate the extreme controls in hull order.
 * @param order Relative angular order of the two candidates.
 * @return Number of extreme controls retained.
 */
int DCubic::ConvexHull(char order[4]) const {
    size_t index;

    /*
     * find top point
     */
    size_t yMin = 0;
    for (index = 1; index < 4; ++index) {
        if (pts_[yMin].y_ > pts_[index].y_ ||
            (pts_[yMin].y_ == pts_[index].y_ && pts_[yMin].x_ > pts_[index].x_)) {
            yMin = index;
        }
    }
    order[0]       = yMin;
    int midX       = -1;
    int backupYMin = -1;
    for (int pass = 0; pass < 2; ++pass) {
        for (index = 0; index < 4; ++index) {
            if (index == yMin) {
                continue;
            }

            /*
             * rotate line from (yMin, index) to axis
             * see if remaining two points are both above or below
             * use this to find mid
             */
            int    mask  = OtherTwo(yMin, index);
            int    side1 = yMin ^ mask;
            int    side2 = index ^ mask;
            DCubic rotPath;

            /*
             * ! if cbc[yMin]==cbc[idx]
             */
            if (!Rotate(*this, yMin, index, rotPath)) {
                order[1] = side1;
                order[2] = side2;
                return 3;
            }
            int sides = Side(rotPath[side1].y_ - rotPath[yMin].y_);
            sides ^= Side(rotPath[side2].y_ - rotPath[yMin].y_);

            /*
             * '2' means one remaining point <0, one >0
             */
            if (sides == 2) {
                if (midX >= 0) {
                    /*
                     * one of the control points is equal to an end point
                     */
                    order[0] = 0;
                    order[1] = 3;
                    if (pts_[1] == pts_[0] || pts_[1] == pts_[3]) {
                        order[2] = 2;
                        return 3;
                    }
                    if (pts_[2] == pts_[0] || pts_[2] == pts_[3]) {
                        order[2] = 1;
                        return 3;
                    }

                    /*
                     * one of the control points may be very nearly but not exactly equal --
                     */
                    double dist1To0        = pts_[1].DistanceSquared(pts_[0]);
                    double dist1To3        = pts_[1].DistanceSquared(pts_[3]);
                    double dist2To0        = pts_[2].DistanceSquared(pts_[0]);
                    double dist2To3        = pts_[2].DistanceSquared(pts_[3]);
                    double smallest1distSq = std::min(dist1To0, dist1To3);
                    double smallest2distSq = std::min(dist2To0, dist2To3);
                    if (ApproximatelyZero(std::min(smallest1distSq, smallest2distSq))) {
                        order[2] = smallest1distSq < smallest2distSq ? 2 : 1;
                        return 3;
                    }
                }
                midX = index;

                /*
                 * '0' means both to one side or the other
                 */
            } else if (sides == 0) {
                backupYMin = index;
            }
        }
        if (midX >= 0) {
            break;
        }
        if (backupYMin < 0) {
            break;
        }
        yMin       = backupYMin;
        backupYMin = -1;
    }
    if (midX < 0) {
        /*
         * choose any other point
         */
        midX = yMin ^ 3;
    }
    int mask  = OtherTwo(yMin, midX);
    int least = yMin ^ mask;
    int most  = midX ^ mask;
    order[0]  = yMin;
    order[1]  = least;

    /*
     * see if mid value is on same side of line (least, most) as yMin
     */
    DCubic midPath;

    /*
     * ! if cbc[least]==cbc[most]
     */
    if (!Rotate(*this, least, most, midPath)) {
        order[2] = midX;
        return 3;
    }
    int midSides = Side(midPath[yMin].y_ - midPath[least].y_);
    midSides ^= Side(midPath[midX].y_ - midPath[least].y_);

    /*
     * if mid point is not between
     */
    if (midSides != 2) {
        order[2] = most;

        /*
         * result is a triangle
         */
        return 3;
    }
    order[2] = midX;
    order[3] = most;

    /*
     * result is a quadralateral
     */
    return 4;
}

}
