/**
 * @file line-intersection.cc
 * @brief Classify isolated line crossings and shared collinear intervals.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "../curve/arithmetic.h"
#include "../curve/line.h"
#include "../curve/point.h"
#include "../storage.h"
#include "intersections.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Remove duplicate endpoint hits from nearly parallel lines.
 * @param parallel Whether the supporting lines are parallel.
 */
void Intersections::CleanUpParallelLines(bool parallel) {
    while (used_ > 2) {
        RemoveOne(1);
    }
    if (used_ == 2 && !parallel) {
        bool startMatch = t_[0][0] == 0 || ZeroOrOne(t_[1][0]);
        bool endMatch   = t_[0][1] == 1 || ZeroOrOne(t_[1][1]);
        if ((!startMatch && !endMatch) || ApproximatelyEqual(t_[0][0], t_[0][1])) {
            if (startMatch && endMatch && (t_[0][0] != 0 || !ZeroOrOne(t_[1][0])) &&
                t_[0][1] == 1 && ZeroOrOne(t_[1][1])) {
                RemoveOne(0);
            } else {
                RemoveOne(endMatch);
            }
        }
    }
    if (used_ == 2) {
        is_coincident_[0] = is_coincident_[1] = 0x03;
    }
}

/**
 * @brief Evaluate contact positions from the stored parameters.
 * @param line Directed line used for projection or intersection.
 * @param used Number of accepted contacts.
 */
void Intersections::ComputePoints(const DLine& line, int used) {
    pt_[0] = line.PtAtT(t_[0][0]);
    if ((used_ = used) == 2) {
        pt_[1] = line.PtAtT(t_[0][1]);
    }
}

/**
 * @brief Solve for contacts between this curve and a directed line.
 * @param a Line endpoints in path units.
 * @param b Line endpoints in path units.
 * @return Number of accepted contacts.
 */
int Intersections::IntersectRay(const DLine& a, const DLine& b) {
    max_              = 2;
    DoubleVector aLen = a[1] - a[0];
    DoubleVector bLen = b[1] - b[0];

    /*
     * Slopes match when denom goes to zero:
     *                       axLen / ayLen ==                   bxLen / byLen
     *     (ayLen * byLen) * axLen / ayLen == (ayLen * byLen) * bxLen / byLen
     *              byLen  * axLen         ==  ayLen          * bxLen
     *              byLen  * axLen         -   ayLen          * bxLen == 0 ( == denom )
     */
    double denom = bLen.y_ * aLen.x_ - aLen.y_ * bLen.x_;
    int    used;
    if (!ApproximatelyZero(denom)) {
        DoubleVector ab0    = a[0] - b[0];
        double       numerA = ab0.y_ * bLen.x_ - bLen.y_ * ab0.x_;
        double       numerB = ab0.y_ * aLen.x_ - aLen.y_ * ab0.x_;
        numerA /= denom;
        numerB /= denom;
        t_[0][0] = numerA;
        t_[1][0] = numerB;
        used     = 1;
    } else {
        /*
         * See if the axis intercepts match:
         *                    ay - ax * ayLen / axLen  ==          by - bx * ayLen / axLen
         *           axLen * (ay - ax * ayLen / axLen) == axLen * (by - bx * ayLen / axLen)
         *           axLen *  ay - ax * ayLen          == axLen *  by - bx * ayLen
         */
        if (!AlmostEqualUlps(
                aLen.x_ * a[0].y_ - aLen.y_ * a[0].x_, aLen.x_ * b[0].y_ - aLen.y_ * b[0].x_)) {
            return used_ = 0;
        }

        /*
         * there's no great answer for intersection points for coincident rays, but return something
         */
        t_[0][0] = t_[1][0] = 0;
        t_[1][0] = t_[1][1] = 1;
        used                = 2;
    }
    ComputePoints(a, used);
    return used_;
}

/*
 * note that this only works if both lines are neither horizontal nor vertical
 */

/**
 * @brief Compute the common geometry of the supplied operands.
 * @param a Line endpoints in path units.
 * @param b Line endpoints in path units.
 * @return Number of accepted contacts.
 */
int Intersections::Intersect(const DLine& a, const DLine& b) {
    /*
     * note that we clean up so that there is no more than two in the end
     */
    max_ = 3;

    /*
     * see if end points intersect the opposite line
     */
    double t;
    for (int iA = 0; iA < 2; ++iA) {
        if ((t = b.ExactPoint(a[iA])) >= 0) {
            Insert(iA, t, a[iA]);
        }
    }
    for (int iB = 0; iB < 2; ++iB) {
        if ((t = a.ExactPoint(b[iB])) >= 0) {
            Insert(t, iB, b[iB]);
        }
    }

    /*
     * Determine the intersection point of two line segments
     *        Return FALSE if the lines don't intersect
     *        from: http://paulbourke.net/geometry/lineline2d/
     */
    double axLen = a[1].x_ - a[0].x_;
    double ayLen = a[1].y_ - a[0].y_;
    double bxLen = b[1].x_ - b[0].x_;
    double byLen = b[1].y_ - b[0].y_;

    /*
     * Slopes match when denom goes to zero:
     *                       axLen / ayLen ==                   bxLen / byLen
     *     (ayLen * byLen) * axLen / ayLen == (ayLen * byLen) * bxLen / byLen
     *              byLen  * axLen         ==  ayLen          * bxLen
     *              byLen  * axLen         -   ayLen          * bxLen == 0 ( == denom )
     */
    double axByLen = axLen * byLen;
    double ayBxLen = ayLen * bxLen;

    /*
     * detect parallel lines the same way here and in GraphAngle operator <
     * so that non-parallel means they are also sortable
     */
    bool unparallel = allow_near_ ? NotAlmostEqualUlpsPin(axByLen, ayBxLen)
                                  : NotAlmostDequalUlps(axByLen, ayBxLen);
    if (unparallel && used_ == 0) {
        double ab0y   = a[0].y_ - b[0].y_;
        double ab0x   = a[0].x_ - b[0].x_;
        double numerA = ab0y * bxLen - byLen * ab0x;
        double numerB = ab0y * axLen - ayLen * ab0x;
        double denom  = axByLen - ayBxLen;
        if (Between(0, numerA, denom) && Between(0, numerB, denom)) {
            t_[0][0] = numerA / denom;
            t_[1][0] = numerB / denom;
            ComputePoints(a, 1);
        }
    }

    /*
     * Allow tracking that both sets of end points are near each other -- the lines are entirely
     *        coincident -- even when the end points are not exactly the same.
     *        Mark this as a 'wild card' for the end points, so that either point is considered
     * totally coincident. Then, avoid folding the lines over each other, but allow either end to
     * mate to the next set of lines.
     */
    if (allow_near_ || !unparallel) {
        double aNearB[2];
        double bNearA[2];
        bool   aNotB[2]  = {false, false};
        bool   bNotA[2]  = {false, false};
        int    nearCount = 0;
        for (int index = 0; index < 2; ++index) {
            aNearB[index] = t = b.NearPoint(a[index], &aNotB[index]);
            nearCount += t >= 0;
            bNearA[index] = t = a.NearPoint(b[index], &bNotA[index]);
            nearCount += t >= 0;
        }
        if (nearCount > 0) {
            /*
             * Skip if each segment contributes to one end point.
             */
            if (nearCount != 2 || aNotB[0] == aNotB[1]) {
                for (int iA = 0; iA < 2; ++iA) {
                    if (!aNotB[iA]) {
                        continue;
                    }
                    int nearer = aNearB[iA] > 0.5;
                    if (!bNotA[nearer]) {
                        continue;
                    }

                    InsertNear(iA, nearer, a[iA], b[nearer]);
                    aNearB[iA]     = -1;
                    bNearA[nearer] = -1;
                    nearCount -= 2;
                }
            }
            if (nearCount > 0) {
                for (int iA = 0; iA < 2; ++iA) {
                    if (aNearB[iA] >= 0) {
                        Insert(iA, aNearB[iA], a[iA]);
                    }
                }
                for (int iB = 0; iB < 2; ++iB) {
                    if (bNearA[iB] >= 0) {
                        Insert(bNearA[iB], iB, b[iB]);
                    }
                }
            }
        }
    }
    CleanUpParallelLines(!unparallel);

    return used_;
}

/**
 * @brief Determine the common range on a horizontal scan line.
 * @param line Directed line used for projection or intersection.
 * @param y Vertical coordinate or scalar component.
 * @return Number of accepted contacts.
 */
static int HorizontalCoincident(const DLine& line, double y) {
    double min = line[0].y_;
    double max = line[1].y_;
    if (min > max) {
        using std::swap;
        swap(min, max);
    }
    if (min > y || max < y) {
        return 0;
    }
    if (AlmostEqualUlps(min, max) && max - min < fabs(line[0].x_ - line[1].x_)) {
        return 2;
    }
    return 1;
}

/**
 * @brief Solve the curve coordinate equation on a fixed axis.
 * @param line Directed line used for projection or intersection.
 * @param y Vertical coordinate or scalar component.
 * @return Parameter at the horizontal crossing.
 */
double Intersections::HorizontalIntercept(const DLine& line, double y) {
    return PinT((y - line[0].y_) / (line[1].y_ - line[0].y_));
}

/**
 * @brief Record contacts with a horizontal edge.
 * @param line Directed line used for projection or intersection.
 * @param left Lower horizontal limit in path units.
 * @param right Upper horizontal limit in path units.
 * @param y Vertical coordinate or scalar component.
 * @param flipped Whether the axis-aligned segment runs in reverse.
 * @return Number of accepted contacts.
 */
int Intersections::Horizontal(
    const DLine& line,
    double       left,
    double       right,
    double       y,
    bool         flipped) {
    /*
     * clean up parallel at the end will limit the result to 2 at the most
     */
    max_ = 3;

    /*
     * see if end points intersect the opposite line
     */
    double            t;
    const DoublePoint leftPt = {left, y};
    if ((t = line.ExactPoint(leftPt)) >= 0) {
        Insert(t, (double)flipped, leftPt);
    }
    if (left != right) {
        const DoublePoint rightPt = {right, y};
        if ((t = line.ExactPoint(rightPt)) >= 0) {
            Insert(t, (double)!flipped, rightPt);
        }
        for (int index = 0; index < 2; ++index) {
            if ((t = DLine::ExactPointH(line[index], left, right, y)) >= 0) {
                Insert((double)index, flipped ? 1 - t : t, line[index]);
            }
        }
    }
    int result = HorizontalCoincident(line, y);
    if (result == 1 && used_ == 0) {
        t_[0][0]          = HorizontalIntercept(line, y);
        double xIntercept = line[0].x_ + t_[0][0] * (line[1].x_ - line[0].x_);
        if (Between(left, xIntercept, right)) {
            t_[1][0] = (xIntercept - left) / (right - left);
            if (flipped) {
                /*
                 * OPTIMIZATION: ? instead of swapping, pass original line, use [1].x_ - [0].x_
                 */
                for (int index = 0; index < result; ++index) {
                    t_[1][index] = 1 - t_[1][index];
                }
            }
            pt_[0].x_ = xIntercept;
            pt_[0].y_ = y;
            used_     = 1;
        }
    }
    if (allow_near_ || result == 2) {
        if ((t = line.NearPoint(leftPt, nullptr)) >= 0) {
            Insert(t, (double)flipped, leftPt);
        }
        if (left != right) {
            const DoublePoint rightPt = {right, y};
            if ((t = line.NearPoint(rightPt, nullptr)) >= 0) {
                Insert(t, (double)!flipped, rightPt);
            }
            for (int index = 0; index < 2; ++index) {
                if ((t = DLine::NearPointH(line[index], left, right, y)) >= 0) {
                    Insert((double)index, flipped ? 1 - t : t, line[index]);
                }
            }
        }
    }
    CleanUpParallelLines(result == 2);
    return used_;
}

/**
 * @brief Determine the common range on a vertical scan line.
 * @param line Directed line used for projection or intersection.
 * @param x Horizontal coordinate or scalar component.
 * @return Number of accepted contacts.
 */
static int VerticalCoincident(const DLine& line, double x) {
    double min = line[0].x_;
    double max = line[1].x_;
    if (min > max) {
        using std::swap;
        swap(min, max);
    }
    if (!PreciselyBetween(min, x, max)) {
        return 0;
    }
    if (AlmostEqualUlps(min, max)) {
        return 2;
    }
    return 1;
}

/**
 * @brief Solve the curve coordinate equation on a fixed axis.
 * @param line Directed line used for projection or intersection.
 * @param x Horizontal coordinate or scalar component.
 * @return Parameter at the vertical crossing.
 */
double Intersections::VerticalIntercept(const DLine& line, double x) {
    return PinT((x - line[0].x_) / (line[1].x_ - line[0].x_));
}

/**
 * @brief Record contacts with a vertical edge.
 * @param line Directed line used for projection or intersection.
 * @param top Lower vertical limit in path units.
 * @param bottom Upper vertical limit in path units.
 * @param x Horizontal coordinate or scalar component.
 * @param flipped Whether the axis-aligned segment runs in reverse.
 * @return Number of accepted contacts.
 */
int Intersections::Vertical(const DLine& line, double top, double bottom, double x, bool flipped) {
    /*
     * cleanup parallel lines will bring this back line
     */
    max_ = 3;

    /*
     * see if end points intersect the opposite line
     */
    double      t;
    DoublePoint topPt = {x, top};
    if ((t = line.ExactPoint(topPt)) >= 0) {
        Insert(t, (double)flipped, topPt);
    }
    if (top != bottom) {
        DoublePoint bottomPt = {x, bottom};
        if ((t = line.ExactPoint(bottomPt)) >= 0) {
            Insert(t, (double)!flipped, bottomPt);
        }
        for (int index = 0; index < 2; ++index) {
            if ((t = DLine::ExactPointV(line[index], top, bottom, x)) >= 0) {
                Insert((double)index, flipped ? 1 - t : t, line[index]);
            }
        }
    }
    int result = VerticalCoincident(line, x);
    if (result == 1 && used_ == 0) {
        t_[0][0]          = VerticalIntercept(line, x);
        double yIntercept = line[0].y_ + t_[0][0] * (line[1].y_ - line[0].y_);
        if (Between(top, yIntercept, bottom)) {
            t_[1][0] = (yIntercept - top) / (bottom - top);
            if (flipped) {
                /*
                 * OPTIMIZATION: instead of swapping, pass original line, use [1].y_ - [0].y_
                 */
                for (int index = 0; index < result; ++index) {
                    t_[1][index] = 1 - t_[1][index];
                }
            }
            pt_[0].x_ = x;
            pt_[0].y_ = yIntercept;
            used_     = 1;
        }
    }
    if (allow_near_ || result == 2) {
        if ((t = line.NearPoint(topPt, nullptr)) >= 0) {
            Insert(t, (double)flipped, topPt);
        }
        if (top != bottom) {
            DoublePoint bottomPt = {x, bottom};
            if ((t = line.NearPoint(bottomPt, nullptr)) >= 0) {
                Insert(t, (double)!flipped, bottomPt);
            }
            for (int index = 0; index < 2; ++index) {
                if ((t = DLine::NearPointV(line[index], top, bottom, x)) >= 0) {
                    Insert((double)index, flipped ? 1 - t : t, line[index]);
                }
            }
        }
    }
    CleanUpParallelLines(result == 2);

    return used_;
}

}
