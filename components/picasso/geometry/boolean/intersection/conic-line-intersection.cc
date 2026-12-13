/**
 * @file conic-line-intersection.cc
 * @brief Isolate intersections of straight edges with rational quadratics.
 */

/*
 * Copyright 2015 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "../curve/arithmetic.h"
#include "../curve/conic.h"
#include "../curve/curve.h"
#include "../curve/line.h"
#include "../curve/point.h"
#include "../curve/quad.h"
#include "../storage.h"
#include "intersections.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Solves the implicit line equation along a rational quadratic.
 */
class LineConicIntersections {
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
     * @brief Initialize the line conic intersections.
     * @param c First scalar operand.
     * @param l Line endpoints in path units.
     * @param i Receives positions and matching curve parameters.
     */
    LineConicIntersections(const DConic& c, const DLine& l, Intersections* i)
        : conic_(c), line_(&l), intersections_(i), allow_near_(true) {
        /*
         * allow short partial coincidence plus discrete intersection
         */
        i->SetMax(4);
    }

    /**
     * @brief Initialize the line conic intersections.
     * @param c First scalar operand.
     */
    LineConicIntersections(const DConic& c) : conic_(c) {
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
            double conicMidT = ((*intersections_)[0][index] + (*intersections_)[0][index + 1]) / 2;
            DoublePoint conicMidPt = conic_.PtAtT(conicMidT);
            double      t          = line_->NearPoint(conicMidPt, nullptr);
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
     * @brief Compute crossings at a fixed vertical coordinate.
     * @param axisIntercept Fixed coordinate of the intersecting axis-aligned line.
     * @param roots Caller storage for distinct real solutions.
     * @return Number of accepted contacts.
     */
    int HorizontalIntersect(double axisIntercept, double roots[2]) {
        double conicVals[] = {conic_[0].y_, conic_[1].y_, conic_[2].y_};
        return this->ValidT(conicVals, axisIntercept, roots);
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
        this->AddExactHorizontalEndPoints(left, right, axisIntercept);
        if (allow_near_) {
            this->AddNearHorizontalEndPoints(left, right, axisIntercept);
        }
        double roots[2];
        int    count = this->HorizontalIntersect(axisIntercept, roots);
        for (int index = 0; index < count; ++index) {
            double      conicT = roots[index];
            DoublePoint pt     = conic_.PtAtT(conicT);

            double lineT = (pt.x_ - left) / (right - left);
            if (this->PinTs(&conicT, &lineT, &pt, POINT_INITIALIZED) &&
                this->UniqueAnswer(conicT, pt)) {
                intersections_->Insert(conicT, lineT, pt);
            }
        }
        if (flipped) {
            intersections_->Flip();
        }
        this->CheckCoincident();
        return intersections_->Used();
    }

    /**
     * @brief Compute the common geometry of the supplied operands.
     * @return Number of accepted contacts.
     */
    int Intersect() {
        this->AddExactEndPoints();
        if (allow_near_) {
            this->AddNearEndPoints();
        }
        double rootVals[2];
        int    roots = this->IntersectRay(rootVals);
        for (int index = 0; index < roots; ++index) {
            double      conicT = rootVals[index];
            double      lineT  = this->FindLineT(conicT);
            DoublePoint pt;
            if (this->PinTs(&conicT, &lineT, &pt, POINT_UNINITIALIZED) &&
                this->UniqueAnswer(conicT, pt)) {
                intersections_->Insert(conicT, lineT, pt);
            }
        }
        this->CheckCoincident();
        return intersections_->Used();
    }

    /**
     * @brief Solve for contacts between this curve and a directed line.
     * @param roots Caller storage for distinct real solutions.
     * @return Number of accepted contacts.
     */
    int IntersectRay(double roots[2]) {
        double adj = (*line_)[1].x_ - (*line_)[0].x_;
        double opp = (*line_)[1].y_ - (*line_)[0].y_;
        double r[3];
        for (int n = 0; n < 3; ++n) {
            r[n] = (conic_[n].y_ - (*line_)[0].y_) * adj - (conic_[n].x_ - (*line_)[0].x_) * opp;
        }
        return this->ValidT(r, 0, roots);
    }

    /**
     * @brief Accept parameters within the unit domain.
     * @param r First scalar operand.
     * @param axisIntercept Fixed coordinate of the intersecting axis-aligned line.
     * @param roots Caller storage for distinct real solutions.
     * @return Number of accepted unit parameters.
     */
    int ValidT(double r[3], double axisIntercept, double roots[2]) {
        double coefficientA = r[2];
        double coefficientB =
            r[1] * conic_.weight_ - axisIntercept * conic_.weight_ + axisIntercept;
        double coefficientC = r[0];

        /*
         * A = a + c - 2*(b*w - xCept*w + xCept)
         */
        coefficientA += coefficientC - 2 * coefficientB;

        /*
         * B = b*w - w * xCept + xCept - a
         */
        coefficientB -= coefficientC;
        coefficientC -= axisIntercept;
        return DQuad::RootsValidT(coefficientA, 2 * coefficientB, coefficientC, roots);
    }

    /**
     * @brief Compute crossings at a fixed horizontal coordinate.
     * @param axisIntercept Fixed coordinate of the intersecting axis-aligned line.
     * @param roots Caller storage for distinct real solutions.
     * @return Number of accepted contacts.
     */
    int VerticalIntersect(double axisIntercept, double roots[2]) {
        double conicVals[] = {conic_[0].x_, conic_[1].x_, conic_[2].x_};
        return this->ValidT(conicVals, axisIntercept, roots);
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
        this->AddExactVerticalEndPoints(top, bottom, axisIntercept);
        if (allow_near_) {
            this->AddNearVerticalEndPoints(top, bottom, axisIntercept);
        }
        double roots[2];
        int    count = this->VerticalIntersect(axisIntercept, roots);
        for (int index = 0; index < count; ++index) {
            double      conicT = roots[index];
            DoublePoint pt     = conic_.PtAtT(conicT);

            double lineT = (pt.y_ - top) / (bottom - top);
            if (this->PinTs(&conicT, &lineT, &pt, POINT_INITIALIZED) &&
                this->UniqueAnswer(conicT, pt)) {
                intersections_->Insert(conicT, lineT, pt);
            }
        }
        if (flipped) {
            intersections_->Flip();
        }
        this->CheckCoincident();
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
        for (int cIndex = 0; cIndex < DConic::point_count_; cIndex += DConic::point_last_) {
            double lineT = line_->ExactPoint(conic_[cIndex]);
            if (lineT < 0) {
                continue;
            }
            double conicT = (double)(cIndex >> 1);
            intersections_->Insert(conicT, lineT, conic_[cIndex]);
        }
    }

    /**
     * @brief Consider approximate endpoint contacts after exact matches.
     */
    void AddNearEndPoints() {
        for (int cIndex = 0; cIndex < DConic::point_count_; cIndex += DConic::point_last_) {
            double conicT = (double)(cIndex >> 1);
            if (intersections_->HasT(conicT)) {
                continue;
            }
            double lineT = line_->NearPoint(conic_[cIndex], nullptr);
            if (lineT < 0) {
                continue;
            }
            intersections_->Insert(conicT, lineT, conic_[cIndex]);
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
            double conicT =
                ((const DCurve*)&conic_)
                    ->NearPoint(ContourPath::CONIC_VERB, (*line_)[lIndex], (*line_)[!lIndex]);
            if (conicT < 0) {
                continue;
            }
            intersections_->Insert(conicT, lineT, (*line_)[lIndex]);
        }
    }

    /**
     * @brief Register the exact horizontal end points.
     * @param left Lower horizontal limit in path units.
     * @param right Upper horizontal limit in path units.
     * @param y Vertical coordinate or scalar component.
     */
    void AddExactHorizontalEndPoints(double left, double right, double y) {
        for (int cIndex = 0; cIndex < DConic::point_count_; cIndex += DConic::point_last_) {
            double lineT = DLine::ExactPointH(conic_[cIndex], left, right, y);
            if (lineT < 0) {
                continue;
            }
            double conicT = (double)(cIndex >> 1);
            intersections_->Insert(conicT, lineT, conic_[cIndex]);
        }
    }

    /**
     * @brief Register the near horizontal end points.
     * @param left Lower horizontal limit in path units.
     * @param right Upper horizontal limit in path units.
     * @param y Vertical coordinate or scalar component.
     */
    void AddNearHorizontalEndPoints(double left, double right, double y) {
        for (int cIndex = 0; cIndex < DConic::point_count_; cIndex += DConic::point_last_) {
            double conicT = (double)(cIndex >> 1);
            if (intersections_->HasT(conicT)) {
                continue;
            }
            double lineT = DLine::NearPointH(conic_[cIndex], left, right, y);
            if (lineT < 0) {
                continue;
            }
            intersections_->Insert(conicT, lineT, conic_[cIndex]);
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
        for (int cIndex = 0; cIndex < DConic::point_count_; cIndex += DConic::point_last_) {
            double lineT = DLine::ExactPointV(conic_[cIndex], top, bottom, x);
            if (lineT < 0) {
                continue;
            }
            double conicT = (double)(cIndex >> 1);
            intersections_->Insert(conicT, lineT, conic_[cIndex]);
        }
    }

    /**
     * @brief Register the near vertical end points.
     * @param top Lower vertical limit in path units.
     * @param bottom Upper vertical limit in path units.
     * @param x Horizontal coordinate or scalar component.
     */
    void AddNearVerticalEndPoints(double top, double bottom, double x) {
        for (int cIndex = 0; cIndex < DConic::point_count_; cIndex += DConic::point_last_) {
            double conicT = (double)(cIndex >> 1);
            if (intersections_->HasT(conicT)) {
                continue;
            }
            double lineT = DLine::NearPointV(conic_[cIndex], top, bottom, x);
            if (lineT < 0) {
                continue;
            }
            intersections_->Insert(conicT, lineT, conic_[cIndex]);
        }
        this->AddLineNearEndPoints();
    }

    /**
     * @brief Project a point onto the line parameter.
     * @param t Normalized curve parameter.
     * @return Parameter of the projected point.
     */
    double FindLineT(double t) {
        DoublePoint xy = conic_.PtAtT(t);
        double      dx = (*line_)[1].x_ - (*line_)[0].x_;
        double      dy = (*line_)[1].y_ - (*line_)[0].y_;
        if (fabs(dx) > fabs(dy)) {
            return (xy.x_ - (*line_)[0].x_) / dx;
        }
        return (xy.y_ - (*line_)[0].y_) / dy;
    }

    /**
     * @brief Clamp both contact parameters to their respective unit intervals.
     * @param conicT Parameter on the rational quadratic.
     * @param lineT Parameter along the straight segment.
     * @param pt Candidate position in path coordinates.
     * @param ptSet Whether the position has already been evaluated.
     * @return True when the corrected parameters lie on both segments.
     */
    bool PinTs(double* conicT, double* lineT, DoublePoint* pt, PinTPoint ptSet) {
        if (!ApproximatelyOneOrLessDouble(*lineT)) {
            return false;
        }
        if (!ApproximatelyZeroOrMoreDouble(*lineT)) {
            return false;
        }
        double qT = *conicT = PinT(*conicT);
        double lT = *lineT = PinT(*lineT);
        if (lT == 0 || lT == 1 || (ptSet == POINT_UNINITIALIZED && qT != 0 && qT != 1)) {
            *pt = (*line_).PtAtT(lT);
        } else if (ptSet == POINT_UNINITIALIZED) {
            *pt = conic_.PtAtT(qT);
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
        if (gridPt == conic_[0].AsFloatPoint()) {
            *pt     = conic_[0];
            *conicT = 0;
        } else if (gridPt == conic_[2].AsFloatPoint()) {
            *pt     = conic_[2];
            *conicT = 1;
        }
        return true;
    }

    /**
     * @brief Reject a repeated root of the current polynomial.
     * @param conicT Parameter on the rational quadratic.
     * @param pt Candidate position in path coordinates.
     * @return True when no previously retained root represents this solution.
     */
    bool UniqueAnswer(double conicT, const DoublePoint& pt) {
        for (int inner = 0; inner < intersections_->Used(); ++inner) {
            if (intersections_->Pt(inner) != pt) {
                continue;
            }
            double existingConicT = (*intersections_)[0][inner];
            if (conicT == existingConicT) {
                return false;
            }

            /*
             * check if midway on conic is also same point. If so, discard this
             */
            double      conicMidT  = (existingConicT + conicT) / 2;
            DoublePoint conicMidPt = conic_.PtAtT(conicMidT);
            if (conicMidPt.ApproximatelyEqual(pt)) {
                return false;
            }
        }
        return true;
    }

private:

    /**
     * @brief Weighted quadratic controls.
     */
    const DConic& conic_;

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
 * @param conic Rational quadratic controls and weight.
 * @param left Lower horizontal limit in path units.
 * @param right Upper horizontal limit in path units.
 * @param y Vertical coordinate or scalar component.
 * @param flipped Whether the axis-aligned segment runs in reverse.
 * @return Number of accepted contacts.
 */
int Intersections::Horizontal(
    const DConic& conic,
    double        left,
    double        right,
    double        y,
    bool          flipped) {
    DLine line = {
        {{left, y}, {right, y}}
    };
    LineConicIntersections c(conic, line, this);
    return c.HorizontalIntersect(y, left, right, flipped);
}

/**
 * @brief Record contacts with a vertical edge.
 * @param conic Rational quadratic controls and weight.
 * @param top Lower vertical limit in path units.
 * @param bottom Upper vertical limit in path units.
 * @param x Horizontal coordinate or scalar component.
 * @param flipped Whether the axis-aligned segment runs in reverse.
 * @return Number of accepted contacts.
 */
int Intersections::Vertical(
    const DConic& conic,
    double        top,
    double        bottom,
    double        x,
    bool          flipped) {
    DLine line = {
        {{x, top}, {x, bottom}}
    };
    LineConicIntersections c(conic, line, this);
    return c.VerticalIntersect(x, top, bottom, flipped);
}

/**
 * @brief Compute the common geometry of the supplied operands.
 * @param conic Rational quadratic controls and weight.
 * @param line Directed line used for projection or intersection.
 * @return Number of accepted contacts.
 */
int Intersections::Intersect(const DConic& conic, const DLine& line) {
    LineConicIntersections c(conic, line, this);
    c.AllowNear(allow_near_);
    return c.Intersect();
}

/**
 * @brief Solve for contacts between this curve and a directed line.
 * @param conic Rational quadratic controls and weight.
 * @param line Directed line used for projection or intersection.
 * @return Number of accepted contacts.
 */
int Intersections::IntersectRay(const DConic& conic, const DLine& line) {
    LineConicIntersections c(conic, line, this);
    used_ = c.IntersectRay(t_[0]);
    for (int index = 0; index < used_; ++index) {
        pt_[index] = conic.PtAtT(t_[0][index]);
    }
    return used_;
}

/**
 * @brief Solve the curve coordinate equation on a fixed axis.
 * @param conic Rational quadratic controls and weight.
 * @param y Vertical coordinate or scalar component.
 * @param roots Caller storage for distinct real solutions.
 * @return Number of accepted contacts.
 */
int Intersections::HorizontalIntercept(const DConic& conic, Scalar y, double* roots) {
    LineConicIntersections c(conic);
    return c.HorizontalIntersect(y, roots);
}

/**
 * @brief Solve the curve coordinate equation on a fixed axis.
 * @param conic Rational quadratic controls and weight.
 * @param x Horizontal coordinate or scalar component.
 * @param roots Caller storage for distinct real solutions.
 * @return Number of accepted contacts.
 */
int Intersections::VerticalIntercept(const DConic& conic, Scalar x, double* roots) {
    LineConicIntersections c(conic);
    return c.VerticalIntersect(x, roots);
}

}
