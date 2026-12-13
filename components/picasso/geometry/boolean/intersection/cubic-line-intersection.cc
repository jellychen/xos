/**
 * @file cubic-line-intersection.cc
 * @brief Solve the line equation along a polynomial cubic.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "../curve/arithmetic.h"
#include "../curve/cubic.h"
#include "../curve/curve.h"
#include "../curve/line.h"
#include "../curve/point.h"
#include "../storage.h"
#include "intersections.h"

namespace XOS::Picasso::Detail::Boolean {

/*
 * Find the intersection of a line and cubic by solving for valid t values.
 *
 * Analogous to line-quadratic intersection, solve line-cubic intersection by
 * representing the cubic as:
 *   x = a(1-t)^3 + 2b(1-t)^2t + c(1-t)t^2 + dt^3
 *   y = e(1-t)^3 + 2f(1-t)^2t + g(1-t)t^2 + ht^3
 * and the line as:
 *   y = i*x + j  (if the line is more horizontal)
 * or:
 *   x = i*y + j  (if the line is more vertical)
 *
 * Then using Mathematica, solve for the values of t where the cubic intersects the
 * line:
 *
 *   (in) Resultant[
 *         a*(1 - t)^3 + 3*b*(1 - t)^2*t + 3*c*(1 - t)*t^2 + d*t^3 - x,
 *         e*(1 - t)^3 + 3*f*(1 - t)^2*t + 3*g*(1 - t)*t^2 + h*t^3 - i*x - j, x]
 *   (out) -e     +   j     +
 *        3 e t   - 3 f t   -
 *        3 e t^2 + 6 f t^2 - 3 g t^2 +
 *          e t^3 - 3 f t^3 + 3 g t^3 - h t^3 +
 *      i ( a     -
 *        3 a t + 3 b t +
 *        3 a t^2 - 6 b t^2 + 3 c t^2 -
 *          a t^3 + 3 b t^3 - 3 c t^3 + d t^3 )
 *
 * if i goes to infinity, we can rewrite the line in terms of x. Mathematica:
 *
 *   (in) Resultant[
 *         a*(1 - t)^3 + 3*b*(1 - t)^2*t + 3*c*(1 - t)*t^2 + d*t^3 - i*y - j,
 *         e*(1 - t)^3 + 3*f*(1 - t)^2*t + 3*g*(1 - t)*t^2 + h*t^3 - y,       y]
 *   (out)  a     -   j     -
 *        3 a t   + 3 b t   +
 *        3 a t^2 - 6 b t^2 + 3 c t^2 -
 *          a t^3 + 3 b t^3 - 3 c t^3 + d t^3 -
 *      i ( e     -
 *        3 e t   + 3 f t   +
 *        3 e t^2 - 6 f t^2 + 3 g t^2 -
 *          e t^3 + 3 f t^3 - 3 g t^3 + h t^3 )
 *
 * Solving this with Mathematica produces an expression with hundreds of terms;
 * instead, use Numeric Solutions recipe to solve the cubic.
 *
 * The near-horizontal case, in terms of:  Ax^3 + Bx^2 + Cx + D == 0
 *     A =   (-(-e + 3*f - 3*g + h) + i*(-a + 3*b - 3*c + d)     )
 *     B = 3*(-( e - 2*f +   g    ) + i*( a - 2*b +   c    )     )
 *     C = 3*(-(-e +   f          ) + i*(-a +   b          )     )
 *     D =   (-( e                ) + i*( a                ) + j )
 *
 * The near-vertical case, in terms of:  Ax^3 + Bx^2 + Cx + D == 0
 *     A =   ( (-a + 3*b - 3*c + d) - i*(-e + 3*f - 3*g + h)     )
 *     B = 3*( ( a - 2*b +   c    ) - i*( e - 2*f +   g    )     )
 *     C = 3*( (-a +   b          ) - i*(-e +   f          )     )
 *     D =   ( ( a                ) - i*( e                ) - j )
 *
 * For horizontal lines:
 * (in) Resultant[
 *       a*(1 - t)^3 + 3*b*(1 - t)^2*t + 3*c*(1 - t)*t^2 + d*t^3 - j,
 *       e*(1 - t)^3 + 3*f*(1 - t)^2*t + 3*g*(1 - t)*t^2 + h*t^3 - y, y]
 * (out)  e     -   j     -
 *      3 e t   + 3 f t   +
 *      3 e t^2 - 6 f t^2 + 3 g t^2 -
 *        e t^3 + 3 f t^3 - 3 g t^3 + h t^3
 */

/**
 * @brief Solves the implicit line equation along a cubic.
 */
class LineCubicIntersections {
public:

    /**
     * @brief Indicates whether the candidate point needs evaluation after parameter
     *     clamping.
     */
    enum PinTPoint {
        /**
         * @brief Point uninitialized for pin tpoint.
         */
        POINT_UNINITIALIZED,

        /**
         * @brief Point initialized for pin tpoint.
         */
        POINT_INITIALIZED
    };

    /**
     * @brief Initialize the line cubic intersections.
     * @param c Control geometry in path coordinates.
     * @param l Line endpoints in path units.
     * @param i Receives positions and matching curve parameters.
     */
    LineCubicIntersections(const DCubic& c, const DLine& l, Intersections* i)
        : cubic_(c), line_(l), intersections_(i), allow_near_(true) {
        i->SetMax(4);
    }

    /**
     * @brief Choose whether nearby endpoints are eligible for snapping.
     * @param allow Degree reduction policy.
     */
    void AllowNear(bool allow) {
        allow_near_ = allow;
    }

    /**
     * @brief Examine the candidate fragments for persistent contact.
     */
    void CheckCoincident() {
        int last = intersections_->Used() - 1;
        for (int index = 0; index < last;) {
            double cubicMidT = ((*intersections_)[0][index] + (*intersections_)[0][index + 1]) / 2;
            DoublePoint cubicMidPt = cubic_.PtAtT(cubicMidT);
            double      t          = line_.NearPoint(cubicMidPt, nullptr);
            if (t < 0) {
                ++index;
                continue;
            }
            if (intersections_->IsCoincident(index)) {
                intersections_->RemoveOne(index);
                --last;
            } else if (intersections_->IsCoincident(index + 1)) {
                intersections_->RemoveOne(index + 1);
                --last;
            } else {
                intersections_->SetCoincident(index++);
            }
            intersections_->SetCoincident(index);
        }
    }

    /*
     * see parallel routine in line quadratic intersections
     */

    /**
     * @brief Solve for contacts between this curve and a directed line.
     * @param roots Caller storage for distinct real solutions.
     * @return Number of accepted contacts.
     */
    int IntersectRay(double roots[3]) {
        double adj = line_[1].x_ - line_[0].x_;
        double opp = line_[1].y_ - line_[0].y_;
        DCubic c;

        for (int n = 0; n < 4; ++n) {
            c[n].x_ = (cubic_[n].y_ - line_[0].y_) * adj - (cubic_[n].x_ - line_[0].x_) * opp;
        }
        double coefficientA, coefficientB, coefficientC, coefficientD;
        DCubic::Coefficients(&c[0].x_, &coefficientA, &coefficientB, &coefficientC, &coefficientD);
        int count =
            DCubic::RootsValidT(coefficientA, coefficientB, coefficientC, coefficientD, roots);
        for (int index = 0; index < count; ++index) {
            DoublePoint calcPt = c.PtAtT(roots[index]);
            if (!ApproximatelyZero(calcPt.x_)) {
                for (int n = 0; n < 4; ++n) {
                    c[n].y_ =
                        (cubic_[n].y_ - line_[0].y_) * opp + (cubic_[n].x_ - line_[0].x_) * adj;
                }
                double extremeTs[6];
                int    extrema = DCubic::FindExtrema(&c[0].x_, extremeTs);
                count          = c.SearchRoots(extremeTs, extrema, 0, DCubic::X_AXIS, roots);
                break;
            }
        }
        return count;
    }

    /**
     * @brief Compute the common geometry of the supplied operands.
     * @return Number of accepted contacts.
     */
    int Intersect() {
        AddExactEndPoints();
        if (allow_near_) {
            AddNearEndPoints();
        }
        double rootVals[3];
        int    roots = IntersectRay(rootVals);
        for (int index = 0; index < roots; ++index) {
            double      cubicT = rootVals[index];
            double      lineT  = FindLineT(cubicT);
            DoublePoint pt;
            if (PinTs(&cubicT, &lineT, &pt, POINT_UNINITIALIZED) && UniqueAnswer(cubicT, pt)) {
                intersections_->Insert(cubicT, lineT, pt);
            }
        }
        CheckCoincident();
        return intersections_->Used();
    }

    /**
     * @brief Compute crossings at a fixed vertical coordinate.
     * @param c Control geometry in path coordinates.
     * @param axisIntercept Fixed coordinate of the intersecting axis-aligned line.
     * @param roots Caller storage for distinct real solutions.
     * @return Number of accepted contacts.
     */
    static int HorizontalIntersect(const DCubic& c, double axisIntercept, double roots[3]) {
        double coefficientA, coefficientB, coefficientC, coefficientD;
        DCubic::Coefficients(&c[0].y_, &coefficientA, &coefficientB, &coefficientC, &coefficientD);
        coefficientD -= axisIntercept;
        int count =
            DCubic::RootsValidT(coefficientA, coefficientB, coefficientC, coefficientD, roots);
        for (int index = 0; index < count; ++index) {
            DoublePoint calcPt = c.PtAtT(roots[index]);
            if (!ApproximatelyEqual(calcPt.y_, axisIntercept)) {
                double extremeTs[6];
                int    extrema = DCubic::FindExtrema(&c[0].y_, extremeTs);
                count = c.SearchRoots(extremeTs, extrema, axisIntercept, DCubic::Y_AXIS, roots);
                break;
            }
        }
        return count;
    }

    /**
     * @brief Compute crossings at a fixed vertical coordinate.
     * @param axisIntercept Fixed coordinate of the intersecting axis-aligned line.
     * @param left Lower horizontal limit in path units.
     * @param right Upper horizontal limit in path units.
     * @param flipped Whether the axis-aligned segment runs in reverse.
     * @return Number of accepted contacts.
     */
    int HorizontalIntersect(double axisIntercept, double left, double right, bool flipped) {
        AddExactHorizontalEndPoints(left, right, axisIntercept);
        if (allow_near_) {
            AddNearHorizontalEndPoints(left, right, axisIntercept);
        }
        double roots[3];
        int    count = HorizontalIntersect(cubic_, axisIntercept, roots);
        for (int index = 0; index < count; ++index) {
            double      cubicT = roots[index];
            DoublePoint pt     = {cubic_.PtAtT(cubicT).x_, axisIntercept};
            double      lineT  = (pt.x_ - left) / (right - left);
            if (PinTs(&cubicT, &lineT, &pt, POINT_INITIALIZED) && UniqueAnswer(cubicT, pt)) {
                intersections_->Insert(cubicT, lineT, pt);
            }
        }
        if (flipped) {
            intersections_->Flip();
        }
        CheckCoincident();
        return intersections_->Used();
    }

    /**
     * @brief Reject a repeated root of the current polynomial.
     * @param cubicT Parameter on the cubic.
     * @param pt Candidate position in path coordinates.
     * @return True when no previously retained root represents this solution.
     */
    bool UniqueAnswer(double cubicT, const DoublePoint& pt) {
        for (int inner = 0; inner < intersections_->Used(); ++inner) {
            if (intersections_->Pt(inner) != pt) {
                continue;
            }
            double existingCubicT = (*intersections_)[0][inner];
            if (cubicT == existingCubicT) {
                return false;
            }

            /*
             * check if midway on cubic is also same point. If so, discard this
             */
            double      cubicMidT  = (existingCubicT + cubicT) / 2;
            DoublePoint cubicMidPt = cubic_.PtAtT(cubicMidT);
            if (cubicMidPt.ApproximatelyEqual(pt)) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Compute crossings at a fixed horizontal coordinate.
     * @param c Control geometry in path coordinates.
     * @param axisIntercept Fixed coordinate of the intersecting axis-aligned line.
     * @param roots Caller storage for distinct real solutions.
     * @return Number of accepted contacts.
     */
    static int VerticalIntersect(const DCubic& c, double axisIntercept, double roots[3]) {
        double coefficientA, coefficientB, coefficientC, coefficientD;
        DCubic::Coefficients(&c[0].x_, &coefficientA, &coefficientB, &coefficientC, &coefficientD);
        coefficientD -= axisIntercept;
        int count =
            DCubic::RootsValidT(coefficientA, coefficientB, coefficientC, coefficientD, roots);
        for (int index = 0; index < count; ++index) {
            DoublePoint calcPt = c.PtAtT(roots[index]);
            if (!ApproximatelyEqual(calcPt.x_, axisIntercept)) {
                double extremeTs[6];
                int    extrema = DCubic::FindExtrema(&c[0].x_, extremeTs);
                count = c.SearchRoots(extremeTs, extrema, axisIntercept, DCubic::X_AXIS, roots);
                break;
            }
        }
        return count;
    }

    /**
     * @brief Compute crossings at a fixed horizontal coordinate.
     * @param axisIntercept Fixed coordinate of the intersecting axis-aligned line.
     * @param top Lower vertical limit in path units.
     * @param bottom Upper vertical limit in path units.
     * @param flipped Whether the axis-aligned segment runs in reverse.
     * @return Number of accepted contacts.
     */
    int VerticalIntersect(double axisIntercept, double top, double bottom, bool flipped) {
        AddExactVerticalEndPoints(top, bottom, axisIntercept);
        if (allow_near_) {
            AddNearVerticalEndPoints(top, bottom, axisIntercept);
        }
        double roots[3];
        int    count = VerticalIntersect(cubic_, axisIntercept, roots);
        for (int index = 0; index < count; ++index) {
            double      cubicT = roots[index];
            DoublePoint pt     = {axisIntercept, cubic_.PtAtT(cubicT).y_};
            double      lineT  = (pt.y_ - top) / (bottom - top);
            if (PinTs(&cubicT, &lineT, &pt, POINT_INITIALIZED) && UniqueAnswer(cubicT, pt)) {
                intersections_->Insert(cubicT, lineT, pt);
            }
        }
        if (flipped) {
            intersections_->Flip();
        }
        CheckCoincident();
        return intersections_->Used();
    }

protected:

    /**
     * @brief Register the exact end points.
     */
    void AddExactEndPoints() {
        for (int cIndex = 0; cIndex < 4; cIndex += 3) {
            double lineT = line_.ExactPoint(cubic_[cIndex]);
            if (lineT < 0) {
                continue;
            }
            double cubicT = (double)(cIndex >> 1);
            intersections_->Insert(cubicT, lineT, cubic_[cIndex]);
        }
    }

    /*
     * Note that this does not look for endpoints of the line that are near the cubic.
     *        These points are found later when check ends looks for missing points
     */

    /**
     * @brief Consider approximate endpoint contacts after exact matches.
     */
    void AddNearEndPoints() {
        for (int cIndex = 0; cIndex < 4; cIndex += 3) {
            double cubicT = (double)(cIndex >> 1);
            if (intersections_->HasT(cubicT)) {
                continue;
            }
            double lineT = line_.NearPoint(cubic_[cIndex], nullptr);
            if (lineT < 0) {
                continue;
            }
            intersections_->Insert(cubicT, lineT, cubic_[cIndex]);
        }
        this->AddLineNearEndPoints();
    }

    /**
     * @brief Register the line near end points.
     */
    void AddLineNearEndPoints() {
        for (int lIndex = 0; lIndex < 2; ++lIndex) {
            double lineT = (double)lIndex;
            if (intersections_->HasOppT(lineT)) {
                continue;
            }
            double cubicT = ((const DCurve*)&cubic_)
                                ->NearPoint(ContourPath::CUBIC_VERB, line_[lIndex], line_[!lIndex]);
            if (cubicT < 0) {
                continue;
            }
            intersections_->Insert(cubicT, lineT, line_[lIndex]);
        }
    }

    /**
     * @brief Register the exact horizontal end points.
     * @param left Lower horizontal limit in path units.
     * @param right Upper horizontal limit in path units.
     * @param y Vertical coordinate or scalar component.
     */
    void AddExactHorizontalEndPoints(double left, double right, double y) {
        for (int cIndex = 0; cIndex < 4; cIndex += 3) {
            double lineT = DLine::ExactPointH(cubic_[cIndex], left, right, y);
            if (lineT < 0) {
                continue;
            }
            double cubicT = (double)(cIndex >> 1);
            intersections_->Insert(cubicT, lineT, cubic_[cIndex]);
        }
    }

    /**
     * @brief Register the near horizontal end points.
     * @param left Lower horizontal limit in path units.
     * @param right Upper horizontal limit in path units.
     * @param y Vertical coordinate or scalar component.
     */
    void AddNearHorizontalEndPoints(double left, double right, double y) {
        for (int cIndex = 0; cIndex < 4; cIndex += 3) {
            double cubicT = (double)(cIndex >> 1);
            if (intersections_->HasT(cubicT)) {
                continue;
            }
            double lineT = DLine::NearPointH(cubic_[cIndex], left, right, y);
            if (lineT < 0) {
                continue;
            }
            intersections_->Insert(cubicT, lineT, cubic_[cIndex]);
        }
        this->AddLineNearEndPoints();
    }

    /**
     * @brief Register the exact vertical end points.
     * @param top Lower vertical limit in path units.
     * @param bottom Upper vertical limit in path units.
     * @param x Horizontal coordinate or scalar component.
     */
    void AddExactVerticalEndPoints(double top, double bottom, double x) {
        for (int cIndex = 0; cIndex < 4; cIndex += 3) {
            double lineT = DLine::ExactPointV(cubic_[cIndex], top, bottom, x);
            if (lineT < 0) {
                continue;
            }
            double cubicT = (double)(cIndex >> 1);
            intersections_->Insert(cubicT, lineT, cubic_[cIndex]);
        }
    }

    /**
     * @brief Register the near vertical end points.
     * @param top Lower vertical limit in path units.
     * @param bottom Upper vertical limit in path units.
     * @param x Horizontal coordinate or scalar component.
     */
    void AddNearVerticalEndPoints(double top, double bottom, double x) {
        for (int cIndex = 0; cIndex < 4; cIndex += 3) {
            double cubicT = (double)(cIndex >> 1);
            if (intersections_->HasT(cubicT)) {
                continue;
            }
            double lineT = DLine::NearPointV(cubic_[cIndex], top, bottom, x);
            if (lineT < 0) {
                continue;
            }
            intersections_->Insert(cubicT, lineT, cubic_[cIndex]);
        }
        this->AddLineNearEndPoints();
    }

    /**
     * @brief Project a point onto the line parameter.
     * @param t Normalized curve parameter.
     * @return Parameter of the projected point.
     */
    double FindLineT(double t) {
        DoublePoint xy = cubic_.PtAtT(t);
        double      dx = line_[1].x_ - line_[0].x_;
        double      dy = line_[1].y_ - line_[0].y_;
        if (fabs(dx) > fabs(dy)) {
            return (xy.x_ - line_[0].x_) / dx;
        }
        return (xy.y_ - line_[0].y_) / dy;
    }

    /**
     * @brief Clamp both contact parameters to their respective unit intervals.
     * @param cubicT Parameter on the cubic.
     * @param lineT Parameter along the straight segment.
     * @param pt Candidate position in path coordinates.
     * @param ptSet Whether the position has already been evaluated.
     * @return True when the corrected parameters lie on both segments.
     */
    bool PinTs(double* cubicT, double* lineT, DoublePoint* pt, PinTPoint ptSet) {
        if (!ApproximatelyOneOrLess(*lineT)) {
            return false;
        }
        if (!ApproximatelyZeroOrMore(*lineT)) {
            return false;
        }
        double      cT = *cubicT = PinT(*cubicT);
        double      lT = *lineT = PinT(*lineT);
        DoublePoint lPt         = line_.PtAtT(lT);
        DoublePoint cPt         = cubic_.PtAtT(cT);
        if (!lPt.RoughlyEqual(cPt)) {
            return false;
        }

        /*
         * a binary search like quad/quad intersection to find more precise t values
         */
        if (lT == 0 || lT == 1 || (ptSet == POINT_UNINITIALIZED && cT != 0 && cT != 1)) {
            *pt = lPt;
        } else if (ptSet == POINT_UNINITIALIZED) {
            *pt = cPt;
        }
        FloatPoint gridPt = pt->AsFloatPoint();
        if (gridPt == line_[0].AsFloatPoint()) {
            *lineT = 0;
        } else if (gridPt == line_[1].AsFloatPoint()) {
            *lineT = 1;
        }
        if (gridPt == cubic_[0].AsFloatPoint() && ApproximatelyEqual(*cubicT, 0)) {
            *cubicT = 0;
        } else if (gridPt == cubic_[3].AsFloatPoint() && ApproximatelyEqual(*cubicT, 1)) {
            *cubicT = 1;
        }
        return true;
    }

private:

    /**
     * @brief Polynomial cubic controls.
     */
    const DCubic& cubic_;

    /**
     * @brief Directed line endpoints.
     */
    const DLine& line_;

    /**
     * @brief Destination for paired parameters and contact coordinates.
     */
    Intersections* intersections_;

    /**
     * @brief Whether near-endpoint contacts may be snapped to a shared vertex.
     */
    bool allow_near_;
};

/**
 * @brief Record contacts with a horizontal edge.
 * @param cubic Cubic controls in path order.
 * @param left Lower horizontal limit in path units.
 * @param right Upper horizontal limit in path units.
 * @param y Vertical coordinate or scalar component.
 * @param flipped Whether the axis-aligned segment runs in reverse.
 * @return Number of accepted contacts.
 */
int Intersections::Horizontal(
    const DCubic& cubic,
    double        left,
    double        right,
    double        y,
    bool          flipped) {
    DLine line = {
        {{left, y}, {right, y}}
    };
    LineCubicIntersections c(cubic, line, this);
    return c.HorizontalIntersect(y, left, right, flipped);
}

/**
 * @brief Record contacts with a vertical edge.
 * @param cubic Cubic controls in path order.
 * @param top Lower vertical limit in path units.
 * @param bottom Upper vertical limit in path units.
 * @param x Horizontal coordinate or scalar component.
 * @param flipped Whether the axis-aligned segment runs in reverse.
 * @return Number of accepted contacts.
 */
int Intersections::Vertical(
    const DCubic& cubic,
    double        top,
    double        bottom,
    double        x,
    bool          flipped) {
    DLine line = {
        {{x, top}, {x, bottom}}
    };
    LineCubicIntersections c(cubic, line, this);
    return c.VerticalIntersect(x, top, bottom, flipped);
}

/**
 * @brief Compute the common geometry of the supplied operands.
 * @param cubic Cubic controls in path order.
 * @param line Directed line used for projection or intersection.
 * @return Number of accepted contacts.
 */
int Intersections::Intersect(const DCubic& cubic, const DLine& line) {
    LineCubicIntersections c(cubic, line, this);
    c.AllowNear(allow_near_);
    return c.Intersect();
}

/**
 * @brief Solve for contacts between this curve and a directed line.
 * @param cubic Cubic controls in path order.
 * @param line Directed line used for projection or intersection.
 * @return Number of accepted contacts.
 */
int Intersections::IntersectRay(const DCubic& cubic, const DLine& line) {
    LineCubicIntersections c(cubic, line, this);
    used_ = c.IntersectRay(t_[0]);
    for (int index = 0; index < used_; ++index) {
        pt_[index] = cubic.PtAtT(t_[0][index]);
    }
    return used_;
}

/*
 * DCubic accessors to Intersection utilities
 */

/**
 * @brief Compute crossings at a fixed vertical coordinate.
 * @param yIntercept Vertical position of the horizontal probe.
 * @param roots Caller storage for distinct real solutions.
 * @return Number of accepted contacts.
 */
int DCubic::HorizontalIntersect(double yIntercept, double roots[3]) const {
    return LineCubicIntersections::HorizontalIntersect(*this, yIntercept, roots);
}

/**
 * @brief Compute crossings at a fixed horizontal coordinate.
 * @param xIntercept Horizontal position of the vertical probe.
 * @param roots Caller storage for distinct real solutions.
 * @return Number of accepted contacts.
 */
int DCubic::VerticalIntersect(double xIntercept, double roots[3]) const {
    return LineCubicIntersections::VerticalIntersect(*this, xIntercept, roots);
}

}
