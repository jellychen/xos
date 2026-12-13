/**
 * @file quad-line-intersection.cc
 * @brief Solve the line equation along a quadratic Bézier.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "../curve/arithmetic.h"
#include "../curve/curve.h"
#include "../curve/line.h"
#include "../curve/point.h"
#include "../curve/quad.h"
#include "../storage.h"
#include "intersections.h"

namespace XOS::Picasso::Detail::Boolean {

/*
 * Find the intersection of a line and quadratic by solving for valid t values.
 *
 * From
 * http://stackoverflow.com/questions/1853637/how-to-find-the-mathematical-function-defining-a-bezier-curve
 *
 * "A Bezier curve is a parametric function. A quadratic Bezier curve (i.e. three
 * control points) can be expressed as: F(t) = A(1 - t)^2 + B(1 - t)t + Ct^2 where
 * A, B and C are points and t goes from zero to one.
 *
 * This will give you two equations:
 *
 *   x = a(1 - t)^2 + b(1 - t)t + ct^2
 *   y = d(1 - t)^2 + e(1 - t)t + ft^2
 *
 * If you add for instance the line equation (y = kx + m) to that, you'll end up
 * with three equations and three unknowns (x, y and t)."
 *
 * Similar to above, the quadratic is represented as
 *   x = a(1-t)^2 + 2b(1-t)t + ct^2
 *   y = d(1-t)^2 + 2e(1-t)t + ft^2
 * and the line as
 *   y = g*x + h
 *
 * Using Mathematica, solve for the values of t where the quadratic intersects the
 * line:
 *
 *   (in)  t1 = Resultant[a*(1 - t)^2 + 2*b*(1 - t)*t + c*t^2 - x,
 *                        d*(1 - t)^2 + 2*e*(1 - t)*t  + f*t^2 - g*x - h, x]
 *   (out) -d + h + 2 d t - 2 e t - d t^2 + 2 e t^2 - f t^2 +
 *          g  (a - 2 a t + 2 b t + a t^2 - 2 b t^2 + c t^2)
 *   (in)  Solve[t1 == 0, t]
 *   (out) {
 *     {t -> (-2 d + 2 e +   2 a g - 2 b g    -
 *       Sqrt[(2 d - 2 e -   2 a g + 2 b g)^2 -
 *           4 (-d + 2 e - f + a g - 2 b g    + c g) (-d + a g + h)]) /
 *          (2 (-d + 2 e - f + a g - 2 b g    + c g))
 *          },
 *     {t -> (-2 d + 2 e +   2 a g - 2 b g    +
 *       Sqrt[(2 d - 2 e -   2 a g + 2 b g)^2 -
 *           4 (-d + 2 e - f + a g - 2 b g    + c g) (-d + a g + h)]) /
 *          (2 (-d + 2 e - f + a g - 2 b g    + c g))
 *          }
 *         }
 *
 * Using the results above (when the line tends towards horizontal)
 *        A =   (-(d - 2*e + f) + g*(a - 2*b + c)     )
 *        B = 2*( (d -   e    ) - g*(a -   b    )     )
 *        C =   (-(d          ) + g*(a          ) + h )
 *
 * If g goes to infinity, we can rewrite the line in terms of x.
 *   x = g'*y + h'
 *
 * And solve accordingly in Mathematica:
 *
 *   (in)  t2 = Resultant[a*(1 - t)^2 + 2*b*(1 - t)*t + c*t^2 - g'*y - h',
 *                        d*(1 - t)^2 + 2*e*(1 - t)*t  + f*t^2 - y, y]
 *   (out)  a - h' - 2 a t + 2 b t + a t^2 - 2 b t^2 + c t^2 -
 *          g'  (d - 2 d t + 2 e t + d t^2 - 2 e t^2 + f t^2)
 *   (in)  Solve[t2 == 0, t]
 *   (out) {
 *     {t -> (2 a - 2 b -   2 d g' + 2 e g'    -
 *     Sqrt[(-2 a + 2 b +   2 d g' - 2 e g')^2 -
 *           4 (a - 2 b + c - d g' + 2 e g' - f g') (a - d g' - h')]) /
 *          (2 (a - 2 b + c - d g' + 2 e g' - f g'))
 *          },
 *     {t -> (2 a - 2 b -   2 d g' + 2 e g'    +
 *     Sqrt[(-2 a + 2 b +   2 d g' - 2 e g')^2 -
 *           4 (a - 2 b + c - d g' + 2 e g' - f g') (a - d g' - h')])/
 *          (2 (a - 2 b + c - d g' + 2 e g' - f g'))
 *          }
 *         }
 *
 * Thus, if the slope of the line tends towards vertical, we use:
 *        A =   ( (a - 2*b + c) - g'*(d  - 2*e + f)      )
 *        B = 2*(-(a -   b    ) + g'*(d  -   e    )      )
 *        C =   ( (a          ) - g'*(d           ) - h' )
 */

/**
 * @brief Solves the implicit line equation along a polynomial quadratic.
 */
class LineQuadraticIntersections {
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
     * @brief Initialize the line quadratic intersections.
     * @param q Control geometry in path coordinates.
     * @param l Line endpoints in path units.
     * @param i Receives positions and matching curve parameters.
     */
    LineQuadraticIntersections(const DQuad& q, const DLine& l, Intersections* i)
        : quad_(q), line_(&l), intersections_(i), allow_near_(true) {
        /*
         * allow short partial coincidence plus discrete intersections
         */
        i->SetMax(5);
    }

    /**
     * @brief Initialize the line quadratic intersections.
     * @param q Control geometry in path coordinates.
     */
    LineQuadraticIntersections(const DQuad& q) : quad_(q) {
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
            double quadMidT = ((*intersections_)[0][index] + (*intersections_)[0][index + 1]) / 2;
            DoublePoint quadMidPt = quad_.PtAtT(quadMidT);
            double      t         = line_->NearPoint(quadMidPt, nullptr);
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

    /**
     * @brief Solve for contacts between this curve and a directed line.
     * @param roots Caller storage for distinct real solutions.
     * @return Number of accepted contacts.
     */
    int IntersectRay(double roots[2]) {
        /*
         *             solve by rotating line+quad so line is horizontal, then finding the roots
         *             set up matrix to rotate quad to x-axis
         *             |cos(a) -sin(a)|
         *             |sin(a)  cos(a)|
         *             note that cos(a) = A(djacent) / Hypoteneuse
         *                       sin(a) = O(pposite) / Hypoteneuse
         *             since we are computing Ts, we can ignore hypoteneuse, the scale factor:
         *             |  A     -O    |
         *             |  O      A    |
         *             A = line[1].x_ - line[0].x_ (adjacent side of the right triangle)
         *             O = line[1].y_ - line[0].y_ (opposite side of the right triangle)
         *             for each of the three points (e.g. n = 0 to 2)
         *             quad[n].y_' = (quad[n].y_ - line[0].y_) * A - (quad[n].x_ - line[0].x_) * O
         */
        double adj = (*line_)[1].x_ - (*line_)[0].x_;
        double opp = (*line_)[1].y_ - (*line_)[0].y_;
        double r[3];
        for (int n = 0; n < 3; ++n) {
            r[n] = (quad_[n].y_ - (*line_)[0].y_) * adj - (quad_[n].x_ - (*line_)[0].x_) * opp;
        }
        double coefficientA = r[2];
        double coefficientB = r[1];
        double coefficientC = r[0];

        /*
         * A = a - 2*b + c
         */
        coefficientA += coefficientC - 2 * coefficientB;

        /*
         * B = -(b - c)
         */
        coefficientB -= coefficientC;
        return DQuad::RootsValidT(coefficientA, 2 * coefficientB, coefficientC, roots);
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
        double rootVals[2];
        int    roots = IntersectRay(rootVals);
        for (int index = 0; index < roots; ++index) {
            double      quadT = rootVals[index];
            double      lineT = FindLineT(quadT);
            DoublePoint pt;
            if (PinTs(&quadT, &lineT, &pt, POINT_UNINITIALIZED) && UniqueAnswer(quadT, pt)) {
                intersections_->Insert(quadT, lineT, pt);
            }
        }
        CheckCoincident();
        return intersections_->Used();
    }

    /**
     * @brief Compute crossings at a fixed vertical coordinate.
     * @param axisIntercept Fixed coordinate of the intersecting axis-aligned line.
     * @param roots Caller storage for distinct real solutions.
     * @return Number of accepted contacts.
     */
    int HorizontalIntersect(double axisIntercept, double roots[2]) {
        /*
         * f
         */
        double coefficientD = quad_[2].y_;

        /*
         * e
         */
        double coefficientE = quad_[1].y_;

        /*
         * d
         */
        double coefficientF = quad_[0].y_;

        /*
         * D = d - 2*e + f
         */
        coefficientD += coefficientF - 2 * coefficientE;

        /*
         * E = -(d - e)
         */
        coefficientE -= coefficientF;
        coefficientF -= axisIntercept;
        return DQuad::RootsValidT(coefficientD, 2 * coefficientE, coefficientF, roots);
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
        double rootVals[2];
        int    roots = HorizontalIntersect(axisIntercept, rootVals);
        for (int index = 0; index < roots; ++index) {
            double      quadT = rootVals[index];
            DoublePoint pt    = quad_.PtAtT(quadT);
            double      lineT = (pt.x_ - left) / (right - left);
            if (PinTs(&quadT, &lineT, &pt, POINT_INITIALIZED) && UniqueAnswer(quadT, pt)) {
                intersections_->Insert(quadT, lineT, pt);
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
     * @param quadT Parameter on the polynomial quadratic.
     * @param pt Candidate position in path coordinates.
     * @return True when no previously retained root represents this solution.
     */
    bool UniqueAnswer(double quadT, const DoublePoint& pt) {
        for (int inner = 0; inner < intersections_->Used(); ++inner) {
            if (intersections_->Pt(inner) != pt) {
                continue;
            }
            double existingQuadT = (*intersections_)[0][inner];
            if (quadT == existingQuadT) {
                return false;
            }

            /*
             * check if midway on quad is also same point. If so, discard this
             */
            double      quadMidT  = (existingQuadT + quadT) / 2;
            DoublePoint quadMidPt = quad_.PtAtT(quadMidT);
            if (quadMidPt.ApproximatelyEqual(pt)) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Compute crossings at a fixed horizontal coordinate.
     * @param axisIntercept Fixed coordinate of the intersecting axis-aligned line.
     * @param roots Caller storage for distinct real solutions.
     * @return Number of accepted contacts.
     */
    int VerticalIntersect(double axisIntercept, double roots[2]) {
        /*
         * f
         */
        double coefficientD = quad_[2].x_;

        /*
         * e
         */
        double coefficientE = quad_[1].x_;

        /*
         * d
         */
        double coefficientF = quad_[0].x_;

        /*
         * D = d - 2*e + f
         */
        coefficientD += coefficientF - 2 * coefficientE;

        /*
         * E = -(d - e)
         */
        coefficientE -= coefficientF;
        coefficientF -= axisIntercept;
        return DQuad::RootsValidT(coefficientD, 2 * coefficientE, coefficientF, roots);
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
        double rootVals[2];
        int    roots = VerticalIntersect(axisIntercept, rootVals);
        for (int index = 0; index < roots; ++index) {
            double      quadT = rootVals[index];
            DoublePoint pt    = quad_.PtAtT(quadT);
            double      lineT = (pt.y_ - top) / (bottom - top);
            if (PinTs(&quadT, &lineT, &pt, POINT_INITIALIZED) && UniqueAnswer(quadT, pt)) {
                intersections_->Insert(quadT, lineT, pt);
            }
        }
        if (flipped) {
            intersections_->Flip();
        }
        CheckCoincident();
        return intersections_->Used();
    }

protected:

    /*
     * add endpoints first to get zero and one t values exactly
     */

    /**
     * @brief Register the exact end points.
     */
    void AddExactEndPoints() {
        for (int qIndex = 0; qIndex < 3; qIndex += 2) {
            double lineT = line_->ExactPoint(quad_[qIndex]);
            if (lineT < 0) {
                continue;
            }
            double quadT = (double)(qIndex >> 1);
            intersections_->Insert(quadT, lineT, quad_[qIndex]);
        }
    }

    /**
     * @brief Consider approximate endpoint contacts after exact matches.
     */
    void AddNearEndPoints() {
        for (int qIndex = 0; qIndex < 3; qIndex += 2) {
            double quadT = (double)(qIndex >> 1);
            if (intersections_->HasT(quadT)) {
                continue;
            }
            double lineT = line_->NearPoint(quad_[qIndex], nullptr);
            if (lineT < 0) {
                continue;
            }
            intersections_->Insert(quadT, lineT, quad_[qIndex]);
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
            double quadT =
                ((const DCurve*)&quad_)
                    ->NearPoint(ContourPath::QUAD_VERB, (*line_)[lIndex], (*line_)[!lIndex]);
            if (quadT < 0) {
                continue;
            }
            intersections_->Insert(quadT, lineT, (*line_)[lIndex]);
        }
    }

    /**
     * @brief Register the exact horizontal end points.
     * @param left Lower horizontal limit in path units.
     * @param right Upper horizontal limit in path units.
     * @param y Vertical coordinate or scalar component.
     */
    void AddExactHorizontalEndPoints(double left, double right, double y) {
        for (int qIndex = 0; qIndex < 3; qIndex += 2) {
            double lineT = DLine::ExactPointH(quad_[qIndex], left, right, y);
            if (lineT < 0) {
                continue;
            }
            double quadT = (double)(qIndex >> 1);
            intersections_->Insert(quadT, lineT, quad_[qIndex]);
        }
    }

    /**
     * @brief Register the near horizontal end points.
     * @param left Lower horizontal limit in path units.
     * @param right Upper horizontal limit in path units.
     * @param y Vertical coordinate or scalar component.
     */
    void AddNearHorizontalEndPoints(double left, double right, double y) {
        for (int qIndex = 0; qIndex < 3; qIndex += 2) {
            double quadT = (double)(qIndex >> 1);
            if (intersections_->HasT(quadT)) {
                continue;
            }
            double lineT = DLine::NearPointH(quad_[qIndex], left, right, y);
            if (lineT < 0) {
                continue;
            }
            intersections_->Insert(quadT, lineT, quad_[qIndex]);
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
        for (int qIndex = 0; qIndex < 3; qIndex += 2) {
            double lineT = DLine::ExactPointV(quad_[qIndex], top, bottom, x);
            if (lineT < 0) {
                continue;
            }
            double quadT = (double)(qIndex >> 1);
            intersections_->Insert(quadT, lineT, quad_[qIndex]);
        }
    }

    /**
     * @brief Register the near vertical end points.
     * @param top Lower vertical limit in path units.
     * @param bottom Upper vertical limit in path units.
     * @param x Horizontal coordinate or scalar component.
     */
    void AddNearVerticalEndPoints(double top, double bottom, double x) {
        for (int qIndex = 0; qIndex < 3; qIndex += 2) {
            double quadT = (double)(qIndex >> 1);
            if (intersections_->HasT(quadT)) {
                continue;
            }
            double lineT = DLine::NearPointV(quad_[qIndex], top, bottom, x);
            if (lineT < 0) {
                continue;
            }
            intersections_->Insert(quadT, lineT, quad_[qIndex]);
        }
        this->AddLineNearEndPoints();
    }

    /**
     * @brief Project a point onto the line parameter.
     * @param t Normalized curve parameter.
     * @return Parameter of the projected point.
     */
    double FindLineT(double t) {
        DoublePoint xy = quad_.PtAtT(t);
        double      dx = (*line_)[1].x_ - (*line_)[0].x_;
        double      dy = (*line_)[1].y_ - (*line_)[0].y_;
        if (fabs(dx) > fabs(dy)) {
            return (xy.x_ - (*line_)[0].x_) / dx;
        }
        return (xy.y_ - (*line_)[0].y_) / dy;
    }

    /**
     * @brief Clamp both contact parameters to their respective unit intervals.
     * @param quadT Parameter on the polynomial quadratic.
     * @param lineT Parameter along the straight segment.
     * @param pt Candidate position in path coordinates.
     * @param ptSet Whether the position has already been evaluated.
     * @return True when the corrected parameters lie on both segments.
     */
    bool PinTs(double* quadT, double* lineT, DoublePoint* pt, PinTPoint ptSet) {
        if (!ApproximatelyOneOrLessDouble(*lineT)) {
            return false;
        }
        if (!ApproximatelyZeroOrMoreDouble(*lineT)) {
            return false;
        }
        double qT = *quadT = PinT(*quadT);
        double lT = *lineT = PinT(*lineT);
        if (lT == 0 || lT == 1 || (ptSet == POINT_UNINITIALIZED && qT != 0 && qT != 1)) {
            *pt = (*line_).PtAtT(lT);
        } else if (ptSet == POINT_UNINITIALIZED) {
            *pt = quad_.PtAtT(qT);
        }
        FloatPoint gridPt = pt->AsFloatPoint();
        if (DoublePoint::ApproximatelyEqual(gridPt, (*line_)[0].AsFloatPoint())) {
            *pt    = (*line_)[0];
            *lineT = 0;
        } else if (DoublePoint::ApproximatelyEqual(gridPt, (*line_)[1].AsFloatPoint())) {
            *pt    = (*line_)[1];
            *lineT = 1;
        }
        if (intersections_->Used() > 0 && ApproximatelyEqual((*intersections_)[1][0], *lineT)) {
            return false;
        }
        if (gridPt == quad_[0].AsFloatPoint()) {
            *pt    = quad_[0];
            *quadT = 0;
        } else if (gridPt == quad_[2].AsFloatPoint()) {
            *pt    = quad_[2];
            *quadT = 1;
        }
        return true;
    }

private:

    /**
     * @brief Polynomial quadratic controls.
     */
    const DQuad& quad_;

    /**
     * @brief Directed line endpoints.
     */
    const DLine* line_;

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
 * @param quad Quadratic controls in path order.
 * @param left Lower horizontal limit in path units.
 * @param right Upper horizontal limit in path units.
 * @param y Vertical coordinate or scalar component.
 * @param flipped Whether the axis-aligned segment runs in reverse.
 * @return Number of accepted contacts.
 */
int Intersections::Horizontal(
    const DQuad& quad,
    double       left,
    double       right,
    double       y,
    bool         flipped) {
    DLine line = {
        {{left, y}, {right, y}}
    };
    LineQuadraticIntersections q(quad, line, this);
    return q.HorizontalIntersect(y, left, right, flipped);
}

/**
 * @brief Record contacts with a vertical edge.
 * @param quad Quadratic controls in path order.
 * @param top Lower vertical limit in path units.
 * @param bottom Upper vertical limit in path units.
 * @param x Horizontal coordinate or scalar component.
 * @param flipped Whether the axis-aligned segment runs in reverse.
 * @return Number of accepted contacts.
 */
int Intersections::Vertical(const DQuad& quad, double top, double bottom, double x, bool flipped) {
    DLine line = {
        {{x, top}, {x, bottom}}
    };
    LineQuadraticIntersections q(quad, line, this);
    return q.VerticalIntersect(x, top, bottom, flipped);
}

/**
 * @brief Compute the common geometry of the supplied operands.
 * @param quad Quadratic controls in path order.
 * @param line Directed line used for projection or intersection.
 * @return Number of accepted contacts.
 */
int Intersections::Intersect(const DQuad& quad, const DLine& line) {
    LineQuadraticIntersections q(quad, line, this);
    q.AllowNear(allow_near_);
    return q.Intersect();
}

/**
 * @brief Solve for contacts between this curve and a directed line.
 * @param quad Quadratic controls in path order.
 * @param line Directed line used for projection or intersection.
 * @return Number of accepted contacts.
 */
int Intersections::IntersectRay(const DQuad& quad, const DLine& line) {
    LineQuadraticIntersections q(quad, line, this);
    used_ = q.IntersectRay(t_[0]);
    for (int index = 0; index < used_; ++index) {
        pt_[index] = quad.PtAtT(t_[0][index]);
    }
    return used_;
}

/**
 * @brief Solve the curve coordinate equation on a fixed axis.
 * @param quad Quadratic controls in path order.
 * @param y Vertical coordinate or scalar component.
 * @param roots Caller storage for distinct real solutions.
 * @return Number of accepted contacts.
 */
int Intersections::HorizontalIntercept(const DQuad& quad, Scalar y, double* roots) {
    LineQuadraticIntersections q(quad);
    return q.HorizontalIntersect(y, roots);
}

/**
 * @brief Solve the curve coordinate equation on a fixed axis.
 * @param quad Quadratic controls in path order.
 * @param x Horizontal coordinate or scalar component.
 * @param roots Caller storage for distinct real solutions.
 * @return Number of accepted contacts.
 */
int Intersections::VerticalIntercept(const DQuad& quad, Scalar x, double* roots) {
    LineQuadraticIntersections q(quad);
    return q.VerticalIntersect(x, roots);
}

/*
 * DQuad accessors to Intersection utilities
 */

/**
 * @brief Compute crossings at a fixed vertical coordinate.
 * @param yIntercept Vertical position of the horizontal probe.
 * @param roots Caller storage for distinct real solutions.
 * @return Number of accepted contacts.
 */
int DQuad::HorizontalIntersect(double yIntercept, double roots[2]) const {
    return Intersections::HorizontalIntercept(*this, yIntercept, roots);
}

/**
 * @brief Compute crossings at a fixed horizontal coordinate.
 * @param xIntercept Horizontal position of the vertical probe.
 * @param roots Caller storage for distinct real solutions.
 * @return Number of accepted contacts.
 */
int DQuad::VerticalIntersect(double xIntercept, double roots[2]) const {
    return Intersections::VerticalIntercept(*this, xIntercept, roots);
}

}
