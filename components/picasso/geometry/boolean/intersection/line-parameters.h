/**
 * @file line-parameters.h
 * @brief Evaluate signed distances to an implicit line.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_INTERSECTION_LINE_PARAMETERS_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_INTERSECTION_LINE_PARAMETERS_H

#include "../curve/cubic.h"
#include "../curve/line.h"
#include "../curve/quad.h"
#include "../storage.h"

namespace XOS::Picasso::Detail::Boolean {

/*
 * Sources
 * computer-aided design - volume 22 number 9 november 1990 pp 538 - 549
 * online at http://cagd.cs.byu.edu/~tom/papers/bezclip.pdf
 * This turns a line segment into a parameterized line, of the form
 * ax + by + c = 0
 * When a^2 + b^2 == 1, the line is normalized.
 * The distance to the line for (x, y) is d(x,y) = ax + by + c
 * Note that the distances below are not necessarily normalized. To get the true
 * distance, it's necessary to either call Normalize() after xxxEndPoints(), or
 * divide the result of xxxDistance() by sqrt(NormalSquared())
 */

/**
 * @brief Implicit line coefficients used for signed distance tests.
 */
class LineParameters {
public:

    /**
     * @brief Add contacts where either cubic terminates on the other.
     * @param pts Control points in path order.
     * @return True when endpoint processing resolved the candidate contacts.
     */
    bool CubicEndPoints(const DCubic& pts) {
        int endIndex = 1;
        CubicEndPoints(pts, 0, endIndex);
        if (Dy() != 0) {
            return true;
        }
        if (Dx() == 0) {
            CubicEndPoints(pts, 0, ++endIndex);

            if (Dy() != 0) {
                return true;
            }
            if (Dx() == 0) {
                /*
                 * line
                 */
                CubicEndPoints(pts, 0, ++endIndex);

                return false;
            }
        }

        /*
         * only worry about y bias when breaking cw/ccw tie
         */
        if (Dx() < 0) {
            return true;
        }

        /*
         * if cubic tangent is on x axis, look at next control point to break tie
         * control point may be approximate, so it must move significantly to account for error
         */
        if (NotAlmostEqualUlps(pts[0].y_, pts[++endIndex].y_)) {
            if (pts[0].y_ > pts[endIndex].y_) {
                /*
                 * push it from 0 to slightly negative (Y() returns -a)
                 */
                a_ = DBL_EPSILON;
            }
            return true;
        }
        if (endIndex == 3) {
            return true;
        }

        if (pts[0].y_ > pts[3].y_) {
            /*
             * push it from 0 to slightly negative (Y() returns -a)
             */
            a_ = DBL_EPSILON;
        }
        return true;
    }

    /**
     * @brief Add contacts where either cubic terminates on the other.
     * @param pts Control points in path order.
     * @param s Second scalar operand.
     * @param e Third scalar operand.
     */
    void CubicEndPoints(const DCubic& pts, int s, int e) {
        a_ = pts[s].y_ - pts[e].y_;
        b_ = pts[e].x_ - pts[s].x_;
        c_ = pts[s].x_ * pts[e].y_ - pts[e].x_ * pts[s].y_;
    }

    /**
     * @brief Extract the cubic controls between two split parameters.
     * @param part Fragment of the original control sequence.
     * @return Restricted cubic in the same coordinate space.
     */
    double CubicPart(const DCubic& part) {
        CubicEndPoints(part);
        if (part[0] == part[1] || ((const DLine&)part[0]).NearRay(part[2])) {
            return PointDistance(part[3]);
        }
        return PointDistance(part[2]);
    }

    /**
     * @brief Test both line endpoints against the other geometry.
     * @param pts Control points in path order.
     */
    void LineEndPoints(const DLine& pts) {
        a_ = pts[0].y_ - pts[1].y_;
        b_ = pts[1].x_ - pts[0].x_;
        c_ = pts[0].x_ * pts[1].y_ - pts[1].x_ * pts[0].y_;
    }

    /**
     * @brief Collect contacts contributed by quadratic endpoints.
     * @param pts Control points in path order.
     * @return True when the endpoint tests resolve the candidate contacts.
     */
    bool QuadEndPoints(const DQuad& pts) {
        QuadEndPoints(pts, 0, 1);
        if (Dy() != 0) {
            return true;
        }
        if (Dx() == 0) {
            QuadEndPoints(pts, 0, 2);
            return false;
        }

        /*
         * only worry about y bias when breaking cw/ccw tie
         */
        if (Dx() < 0) {
            return true;
        }
        if (pts[0].y_ > pts[2].y_) {
            a_ = DBL_EPSILON;
        }
        return true;
    }

    /**
     * @brief Collect contacts contributed by quadratic endpoints.
     * @param pts Control points in path order.
     * @param s Second scalar operand.
     * @param e Third scalar operand.
     */
    void QuadEndPoints(const DQuad& pts, int s, int e) {
        a_ = pts[s].y_ - pts[e].y_;
        b_ = pts[e].x_ - pts[s].x_;
        c_ = pts[s].x_ * pts[e].y_ - pts[e].x_ * pts[s].y_;
    }

    /**
     * @brief Restrict quadratic controls to the selected parameter interval.
     * @param part Fragment of the original control sequence.
     * @return Restricted quadratic in the same coordinate space.
     */
    double QuadPart(const DQuad& part) {
        QuadEndPoints(part);
        return PointDistance(part[2]);
    }

    /**
     * @brief Measure the squared length of the implicit line normal.
     * @return Sum of the squared normal components.
     */
    double NormalSquared() const {
        return a_ * a_ + b_ * b_;
    }

    /**
     * @brief Scale the coefficients to a unit normal where possible.
     * @return True when the normal has usable nonzero length.
     */
    bool Normalize() {
        double normal = sqrt(NormalSquared());
        if (ApproximatelyZero(normal)) {
            a_ = b_ = c_ = 0;
            return false;
        }
        double reciprocal = 1 / normal;
        a_ *= reciprocal;
        b_ *= reciprocal;
        c_ *= reciprocal;
        return true;
    }

    /**
     * @brief Measure the vertical offset to the cubic at the probe coordinate.
     * @param pts Control points in path order.
     * @param distance Candidate separation in path units.
     */
    void CubicDistanceY(const DCubic& pts, DCubic& distance) const {
        double oneThird = 1 / 3.0;
        for (int index = 0; index < 4; ++index) {
            distance[index].x_ = index * oneThird;
            distance[index].y_ = a_ * pts[index].x_ + b_ * pts[index].y_ + c_;
        }
    }

    /**
     * @brief Measure the vertical offset to a quadratic at the probe coordinate.
     * @param pts Control points in path order.
     * @param distance Candidate separation in path units.
     */
    void QuadDistanceY(const DQuad& pts, DQuad& distance) const {
        double oneHalf = 1 / 2.0;
        for (int index = 0; index < 3; ++index) {
            distance[index].x_ = index * oneHalf;
            distance[index].y_ = a_ * pts[index].x_ + b_ * pts[index].y_ + c_;
        }
    }

    /**
     * @brief Measure departure of an interior control from the chord.
     * @param pts Control points in path order.
     * @param index Zero-based position in the active range.
     * @return Separation of the control from the endpoint chord.
     */
    double ControlPtDistance(const DCubic& pts, int index) const {
        return a_ * pts[index].x_ + b_ * pts[index].y_ + c_;
    }

    /**
     * @brief Measure departure of an interior control from the chord.
     * @param pts Control points in path order.
     * @return Separation of the control from the endpoint chord.
     */
    double ControlPtDistance(const DQuad& pts) const {
        return a_ * pts[1].x_ + b_ * pts[1].y_ + c_;
    }

    /**
     * @brief Measure position separation in path coordinates.
     * @param pt Candidate position in path coordinates.
     * @return Separation in path units.
     */
    double PointDistance(const DoublePoint& pt) const {
        return a_ * pt.x_ + b_ * pt.y_ + c_;
    }

    /**
     * @brief Read the horizontal displacement.
     * @return Horizontal difference in path units.
     */
    double Dx() const {
        return b_;
    }

    /**
     * @brief Read the vertical displacement.
     * @return Vertical difference in path units.
     */
    double Dy() const {
        return -a_;
    }

private:

    /**
     * @brief Horizontal coefficient of the implicit line.
     */
    double a_;

    /**
     * @brief Vertical coefficient of the implicit line.
     */
    double b_;

    /**
     * @brief Constant coefficient of the implicit line.
     */
    double c_;
};

}

#endif
