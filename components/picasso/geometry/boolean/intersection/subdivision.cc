/**
 * @file subdivision.cc
 * @brief Refine overlapping parameter intervals into paired curve contacts.
 */

/*
 * Copyright 2014 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "subdivision.h"
#include "../curve/conic.h"
#include "../curve/cubic.h"
#include "../curve/line.h"
#include "../curve/quad.h"
#include "../storage.h"
#include "closest-record.h"
#include "intersections.h"

namespace XOS::Picasso::Detail::Boolean {

using namespace Storage;

/**
 * @brief Record the perpendicular projection on the opposite curve.
 * @param c1 First curve in the contact pair.
 * @param t Normalized curve parameter.
 * @param cPt Candidate curve position.
 * @param c2 Second curve in the contact pair.
 */
void TCoincident::SetPerp(const TCurve& c1, double t, const DoublePoint& cPt, const TCurve& c2) {
    DoubleVector dxdy = c1.DxdyAtT(t);
    DLine        perp = {
        {cPt, {cPt.x_ + dxdy.y_, cPt.y_ - dxdy.x_}}
    };
    Intersections i;
    int           used = i.IntersectRay(c2, perp);

    /*
     * only keep closest
     */
    if (used == 0 || used == 3) {
        this->Init();
        return;
    }
    perp_t_  = i[0][0];
    perp_pt_ = i.Pt(0);

    if (used == 2) {
        double distSq  = (perp_pt_ - cPt).LengthSquared();
        double dist2Sq = (i.Pt(1) - cPt).LengthSquared();
        if (dist2Sq < distSq) {
            perp_t_  = i[0][1];
            perp_pt_ = i.Pt(1);
        }
    }
    match_ = cPt.ApproximatelyEqual(perp_pt_);
}

/**
 * @brief Link a surviving fragment with an overlapping interval on the other curve.
 * @param span Split interval under consideration.
 * @param heap Arena for interval and contact records.
 */
void TSpan::AddBounded(TSpan* span, Arena* heap) {
    TSpanBounded* bounded = heap->Make<TSpanBounded>();
    bounded->bounded_     = span;
    bounded->next_        = bounded_;
    bounded_              = bounded;
}

/**
 * @brief Include the following interval in the current run.
 * @param prior Preceding candidate in traversal order.
 * @return Borrowed tspan within the current operation.
 */
TSpan* TSect::AddFollowing(TSpan* prior) {
    TSpan* result = this->AddOne();

    result->start_t_ = prior ? prior->end_t_ : 0;
    TSpan* next      = prior ? prior->next_ : head_;
    result->end_t_   = next ? next->start_t_ : 1;
    result->prev_    = prior;
    result->next_    = next;
    if (prior) {
        prior->next_ = result;
    } else {
        head_ = result;
    }
    if (next) {
        next->prev_ = result;
    }
    result->ResetBounds(curve_);

    /*
     * world may not be consistent to call validate here
     */
    return result;
}

/**
 * @brief Register a contact confirmed by a perpendicular projection.
 * @param span Split interval under consideration.
 * @param t Normalized curve parameter.
 */
void TSect::AddForPerp(TSpan* span, double t) {
    if (!span->HasOppT(t)) {
        TSpan* priorSpan;
        TSpan* opp = this->SpanAtT(t, &priorSpan);
        if (!opp) {
            opp = this->AddFollowing(priorSpan);
        }
        opp->AddBounded(span, &heap_);
        span->AddBounded(opp, &heap_);
    }
}

/**
 * @brief Locate the nearest parameter on a restricted interval.
 * @param pt Candidate position in path coordinates.
 * @return Parameter of the closest bounded candidate.
 */
double TSpan::ClosestBoundedT(const DoublePoint& pt) const {
    double              result      = -1;
    double              closest     = DBL_MAX;
    const TSpanBounded* testBounded = bounded_;
    while (testBounded) {
        const TSpan* test      = testBounded->bounded_;
        double       startDist = test->PointFirst().DistanceSquared(pt);
        if (closest > startDist) {
            closest = startDist;
            result  = test->start_t_;
        }
        double endDist = test->PointLast().DistanceSquared(pt);
        if (closest > endDist) {
            closest = endDist;
            result  = test->end_t_;
        }
        testBounded = testBounded->next_;
    }

    return result;
}

/**
 * @brief Check whether the candidate is inside the represented range.
 * @param t Normalized curve parameter.
 * @return True when the supplied value lies in the represented range.
 */
bool TSpan::Contains(double t) const {
    const TSpan* work = this;
    do {
        if (Between(work->start_t_, t, work->end_t_)) {
            return true;
        }
    } while ((work = work->next_));
    return false;
}

/**
 * @brief Locate the opposite span.
 * @param opp Corresponding geometry on the other side of the contact.
 * @return Borrowed tspan within the current operation.
 */
TSpan* TSpan::FindOppSpan(const TSpan* opp) const {
    TSpanBounded* bounded = bounded_;
    while (bounded) {
        TSpan* test = bounded->bounded_;
        if (opp == test) {
            return test;
        }
        bounded = bounded->next_;
    }
    return nullptr;
}

/*
 * returns 0 if no hull intersection
 * 1 if hulls intersect
 * 2 if hulls only share a common endpoint
 * -1 if linear and further checking is required
 */

/**
 * @brief Reject separated control polygons before recursive refinement.
 * @param opp Corresponding geometry on the other side of the contact.
 * @param start Start of the directed interval.
 * @param oppStart Initial split on the opposite segment.
 * @return Classification of the hull overlap.
 */
int TSpan::HullCheck(const TSpan* opp, bool* start, bool* oppStart) {
    if (is_linear_) {
        return -1;
    }
    bool ptsInCommon;
    if (OnlyEndPointsInCommon(opp, start, oppStart, &ptsInCommon)) {
        return 2;
    }
    bool linear;
    if (part_->HullIntersects(*opp->part_, &linear)) {
        /*
         * check set true if linear
         */
        if (!linear) {
            return 1;
        }
        is_linear_ = true;
        is_line_   = part_->ControlsInside();
        return ptsInCommon ? 1 : -1;
    }

    /*
     * hull is not linear; check set true if intersected at the end points
     */

    /*
     * 0 or 2
     */
    return ((int)ptsInCommon) << 1;
}

/*
 * OPTIMIZE ? If at_most_end_pts_in_common detects that one quad is near linear,
 * use line intersection to guess a better split than 0.5
 * OPTIMIZE Once at_most_end_pts_in_common detects linear, mark span so all future splits are linear
 */

/**
 * @brief Test the control polygons for a possible common point.
 * @param opp Corresponding geometry on the other side of the contact.
 * @param start Start of the directed interval.
 * @param oppStart Initial split on the opposite segment.
 * @return Number of accepted contacts.
 */
int TSpan::HullsIntersect(TSpan* opp, bool* start, bool* oppStart) {
    if (!bounds_.Intersects(opp->bounds_)) {
        return 0;
    }
    int hullSect = this->HullCheck(opp, start, oppStart);
    if (hullSect >= 0) {
        return hullSect;
    }
    hullSect = opp->HullCheck(this, oppStart, start);
    if (hullSect >= 0) {
        return hullSect;
    }
    return -1;
}

/**
 * @brief Initialize the state required before the first traversal.
 * @param c Control geometry in path coordinates.
 */
void TSpan::Init(const TCurve& c) {
    prev_ = next_ = nullptr;
    start_t_      = 0;
    end_t_        = 1;
    bounded_      = nullptr;
    ResetBounds(c);
}

/**
 * @brief Initialize the axis-aligned enclosure in path units.
 * @param c Control geometry in path coordinates.
 * @return True when the fragment has usable spatial bounds.
 */
bool TSpan::InitBounds(const TCurve& c) {
    if (IsNaN(start_t_) || IsNaN(end_t_)) {
        return false;
    }
    c.SubDivide(start_t_, end_t_, part_);
    bounds_.SetBounds(*part_);
    coin_start_.Init();
    coin_end_.Init();
    bounds_max_ = std::max(bounds_.Width(), bounds_.Height());
    collapsed_  = part_->CheckCollapse();
    has_perp_   = false;
    deleted_    = false;
    return bounds_.Valid();
}

/**
 * @brief Solve for contacts between locally linear fragments.
 * @param span Split interval under consideration.
 * @return True when the linearized intervals have a candidate intersection.
 */
bool TSpan::LinearsIntersect(TSpan* span) {
    int result = this->LinearIntersects(*span->part_);
    if (result <= 1) {
        return ToBool(result);
    }

    result = span->LinearIntersects(*part_);
    return ToBool(result);
}

/**
 * @brief Project the candidate position onto the chord parameter.
 * @param pt Candidate position in path coordinates.
 * @return Fractional distance along the chord.
 */
double TSpan::LinearT(const DoublePoint& pt) const {
    DoubleVector len = this->PointLast() - this->PointFirst();
    return fabs(len.x_) > fabs(len.y_) ? (pt.x_ - this->PointFirst().x_) / len.x_
                                       : (pt.y_ - this->PointFirst().y_) / len.y_;
}

/**
 * @brief Test the chord approximation against the opposite fragment.
 * @param q2 Second quadratic in the pair.
 * @return Number of accepted contacts.
 */
int TSpan::LinearIntersects(const TCurve& q2) const {
    /*
     * looks like q1 is near-linear
     */

    /*
     * the outside points are usually the extremes
     */
    int start = 0, end = part_->PointLast();
    if (!part_->ControlsInside()) {
        /*
         * if there's any question, compute distance to find best outsiders
         */
        double dist = 0;
        for (int outer = 0; outer < this->PointCount() - 1; ++outer) {
            for (int inner = outer + 1; inner < this->PointCount(); ++inner) {
                double test = ((*part_)[outer] - (*part_)[inner]).LengthSquared();
                if (dist > test) {
                    continue;
                }
                dist  = test;
                start = outer;
                end   = inner;
            }
        }
    }

    /*
     * see if q2 is on one side of the line formed by the extreme points
     */
    double origX   = (*part_)[start].x_;
    double origY   = (*part_)[start].y_;
    double adj     = (*part_)[end].x_ - origX;
    double opp     = (*part_)[end].y_ - origY;
    double maxPart = std::max(fabs(adj), fabs(opp));

    /*
     * initialization to shut up warning in release build
     */
    double sign = 0;
    for (int n = 0; n < q2.PointCount(); ++n) {
        double dx     = q2[n].y_ - origY;
        double dy     = q2[n].x_ - origX;
        double maxVal = std::max(maxPart, std::max(fabs(dx), fabs(dy)));
        double test   = (q2[n].y_ - origY) * adj - (q2[n].x_ - origX) * opp;
        if (PreciselyZeroWhenComparedTo(test, maxVal)) {
            return 1;
        }
        if (ApproximatelyZeroWhenComparedTo(test, maxVal)) {
            return 3;
        }
        if (n == 0) {
            sign = test;
            continue;
        }
        if (test * sign < 0) {
            return 1;
        }
    }
    return 0;
}

/**
 * @brief Reject interior crossings when the hulls touch only at their ends.
 * @param opp Corresponding geometry on the other side of the contact.
 * @param start Start of the directed interval.
 * @param oppStart Initial split on the opposite segment.
 * @param ptsInCommon Number of matching controls.
 * @return True when no interior contact is possible.
 */
bool TSpan::OnlyEndPointsInCommon(
    const TSpan* opp,
    bool*        start,
    bool*        oppStart,
    bool*        ptsInCommon) {
    if (opp->PointFirst() == this->PointFirst()) {
        *start = *oppStart = true;
    } else if (opp->PointFirst() == this->PointLast()) {
        *start    = false;
        *oppStart = true;
    } else if (opp->PointLast() == this->PointFirst()) {
        *start    = true;
        *oppStart = false;
    } else if (opp->PointLast() == this->PointLast()) {
        *start = *oppStart = false;
    } else {
        *ptsInCommon = false;
        return false;
    }
    *ptsInCommon = true;
    const DoublePoint *otherPts[4], *oppOtherPts[4];

    /*
     * const DoublePoint* otherPts[this->PointCount() - 1], * oppOtherPts[opp->PointCount() - 1];
     */
    int baseIndex = *start ? 0 : part_->PointLast();
    part_->OtherPts(baseIndex, otherPts);
    opp->part_->OtherPts(*oppStart ? 0 : opp->part_->PointLast(), oppOtherPts);
    const DoublePoint& base = (*part_)[baseIndex];
    for (int o1 = 0; o1 < this->PointCount() - 1; ++o1) {
        DoubleVector v1 = *otherPts[o1] - base;
        for (int o2 = 0; o2 < opp->PointCount() - 1; ++o2) {
            DoubleVector v2 = *oppOtherPts[o2] - base;
            if (v2.Dot(v1) >= 0) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Read the corresponding parameter on the other segment.
 * @param t Normalized curve parameter.
 * @return Borrowed corresponding parameter on the other segment within this operation.
 */
TSpan* TSpan::OppT(double t) const {
    TSpanBounded* bounded = bounded_;
    while (bounded) {
        TSpan* test = bounded->bounded_;
        if (Between(test->start_t_, t, test->end_t_)) {
            return test;
        }
        bounded = bounded->next_;
    }
    return nullptr;
}

/**
 * @brief Release every link to potentially intersecting intervals.
 * @return True when all opposite links were removed.
 */
bool TSpan::RemoveAllBounded() {
    bool          deleteSpan = false;
    TSpanBounded* bounded    = bounded_;
    while (bounded) {
        TSpan* opp = bounded->bounded_;
        deleteSpan |= opp->RemoveBounded(this);
        bounded = bounded->next_;
    }
    return deleteSpan;
}

/**
 * @brief Unlink a rejected interval pair from both curves.
 * @param opp Corresponding geometry on the other side of the contact.
 * @return True when the opposite link was detached.
 */
bool TSpan::RemoveBounded(const TSpan* opp) {
    if (has_perp_) {
        bool          foundStart = false;
        bool          foundEnd   = false;
        TSpanBounded* bounded    = bounded_;
        while (bounded) {
            TSpan* test = bounded->bounded_;
            if (opp != test) {
                foundStart |= Between(test->start_t_, coin_start_.PerpT(), test->end_t_);
                foundEnd |= Between(test->start_t_, coin_end_.PerpT(), test->end_t_);
            }
            bounded = bounded->next_;
        }
        if (!foundStart || !foundEnd) {
            has_perp_ = false;
            coin_start_.Init();
            coin_end_.Init();
        }
    }
    TSpanBounded* bounded = bounded_;
    TSpanBounded* prev    = nullptr;
    while (bounded) {
        TSpanBounded* boundedNext = bounded->next_;
        if (opp == bounded->bounded_) {
            if (prev) {
                prev->next_ = boundedNext;
                return false;
            } else {
                bounded_ = boundedNext;
                return bounded_ == nullptr;
            }
        }
        prev    = bounded;
        bounded = boundedNext;
    }

    return false;
}

/**
 * @brief Insert an interval boundary at the specified parameter.
 * @param work Scratch storage for intermediate values.
 * @param t Normalized curve parameter.
 * @param heap Arena for interval and contact records.
 * @return True when the new interval boundary could be inserted.
 */
bool TSpan::SplitAt(TSpan* work, double t, Arena* heap) {
    start_t_ = t;
    end_t_   = work->end_t_;
    if (start_t_ == end_t_) {
        collapsed_ = true;
        return false;
    }
    work->end_t_ = t;
    if (work->start_t_ == work->end_t_) {
        work->collapsed_ = true;
        return false;
    }
    prev_       = work;
    next_       = work->next_;
    is_linear_  = work->is_linear_;
    is_line_    = work->is_line_;
    work->next_ = this;
    if (next_) {
        next_->prev_ = this;
    }
    TSpanBounded* bounded = work->bounded_;
    bounded_              = nullptr;
    while (bounded) {
        this->AddBounded(bounded->bounded_, heap);
        bounded = bounded->next_;
    }
    bounded = bounded_;
    while (bounded) {
        bounded->bounded_->AddBounded(this, heap);
        bounded = bounded->next_;
    }
    return true;
}

/**
 * @brief Seed subdivision with the complete unit interval.
 * @param c Control geometry in path coordinates.
 */
TSect::TSect(const TCurve& c)
    : curve_(c),
      heap_(sizeof(TSpan) * 4),
      coincident_(nullptr),
      deleted_(nullptr),
      active_count_(0),
      hung_(false) {
    this->ResetRemovedEnds();
    head_ = this->AddOne();

    head_->Init(c);
}

/**
 * @brief Allocate or recycle a subdivision interval.
 * @return Borrowed tspan within the current operation.
 */
TSpan* TSect::AddOne() {
    TSpan* result;
    if (deleted_) {
        result   = deleted_;
        deleted_ = result->next_;
    } else {
        result = heap_.Make<TSpan>(curve_, heap_);
    }
    result->Reset();
    result->has_perp_ = false;
    result->deleted_  = false;
    ++active_count_;

    return result;
}

/**
 * @brief Bisect the transition between overlapping and separated fragments.
 * @param sect2 Subdivision intervals of the second curve.
 * @param tStart Lower limit of the parameter interval.
 * @param tStep Increment between successive parameter probes.
 * @param resultT Receives the refined parameter.
 * @param oppT Normalized parameter on the opposite curve.
 * @param oppFirst Whether the opposite segment precedes the primary one.
 * @return True when refinement found an overlap boundary.
 */
bool TSect::BinarySearchCoin(
    TSect*  sect2,
    double  tStart,
    double  tStep,
    double* resultT,
    double* oppT,
    TSpan** oppFirst) {
    TSpan  work(curve_, heap_);
    double result = work.start_t_ = work.end_t_ = tStart;

    DoublePoint   last = curve_.PtAtT(tStart);
    DoublePoint   oppPt;
    bool          flip      = false;
    bool          contained = false;
    bool          down      = tStep < 0;
    const TCurve& opp       = sect2->curve_;
    do {
        tStep *= 0.5;
        work.start_t_ += tStep;
        if (flip) {
            tStep = -tStep;
            flip  = false;
        }
        work.InitBounds(curve_);
        if (work.collapsed_) {
            return false;
        }
        if (last.ApproximatelyEqual(work.PointFirst())) {
            break;
        }
        last = work.PointFirst();
        work.coin_start_.SetPerp(curve_, work.start_t_, last, opp);
        if (work.coin_start_.IsMatch()) {
            double oppTTest = work.coin_start_.PerpT();
            if (sect2->head_->Contains(oppTTest)) {
                *oppT     = oppTTest;
                oppPt     = work.coin_start_.PerpPt();
                contained = true;
                if (down ? result <= work.start_t_ : result >= work.start_t_) {
                    *oppFirst = nullptr;
                    return false;
                }
                result = work.start_t_;
                continue;
            }
        }
        tStep = -tStep;
        flip  = true;
    } while (true);
    if (!contained) {
        return false;
    }
    if (last.ApproximatelyEqual(curve_[0])) {
        result = 0;
    } else if (last.ApproximatelyEqual(this->PointLast())) {
        result = 1;
    }
    if (oppPt.ApproximatelyEqual(opp[0])) {
        *oppT = 0;
    } else if (oppPt.ApproximatelyEqual(sect2->PointLast())) {
        *oppT = 1;
    }
    *resultT = result;
    return true;
}

/*
 * OPTIMIZE ? keep a sorted list of sizes in the form of a doubly-linked list in quad span
 * so that each quad sect has a pointer to the largest, and can update it as spans
 * are split
 */

/**
 * @brief Read the longer side of the curve bounds.
 * @return Borrowed longer side of the curve bounds within this operation.
 */
TSpan* TSect::BoundsMax() {
    TSpan* test       = head_;
    TSpan* largest    = head_;
    bool   lCollapsed = largest->collapsed_;
    int    safetyNet  = 10000;
    while ((test = test->next_)) {
        if (!--safetyNet) {
            hung_ = true;
            return nullptr;
        }
        bool tCollapsed = test->collapsed_;
        if ((lCollapsed && !tCollapsed) ||
            (lCollapsed == tCollapsed && largest->bounds_max_ < test->bounds_max_)) {
            largest    = test;
            lCollapsed = test->collapsed_;
        }
    }
    return largest;
}

/**
 * @brief Compare matching intervals for persistent contact.
 * @param sect2 Subdivision intervals of the second curve.
 * @return True when the intermediate controls agree along the candidate run.
 */
bool TSect::CoincidentCheck(TSect* sect2) {
    TSpan* first = head_;
    if (!first) {
        return false;
    }
    TSpan *last, *next;
    do {
        int consecutive = this->CountConsecutiveSpans(first, &last);
        next            = last->next_;
        if (consecutive < 9) {
            continue;
        }
        this->ComputePerpendiculars(sect2, first, last);

        /*
         * check to see if a range of points are on the curve
         */
        TSpan* coinStart = first;
        do {
            bool success = this->ExtractCoincident(sect2, coinStart, last, &coinStart);
            if (!success) {
                return false;
            }
        } while (coinStart && !last->deleted_);
        if (!head_ || !sect2->head_) {
            break;
        }
        if (!next || next->deleted_) {
            break;
        }
    } while ((first = next));
    return true;
}

/**
 * @brief Record an overlap established by matching endpoints.
 * @param sect2 Subdivision intervals of the second curve.
 * @param start1s Initial vertex of the starting interval.
 * @param start1e Terminal vertex of the starting interval.
 */
void TSect::CoincidentForce(TSect* sect2, double start1s, double start1e) {
    TSpan* first    = head_;
    TSpan* last     = this->Tail();
    TSpan* oppFirst = sect2->head_;
    TSpan* oppLast  = sect2->Tail();
    if (!last || !oppLast) {
        return;
    }
    bool deleteEmptySpans = this->UpdateBounded(first, last, oppFirst);
    deleteEmptySpans |= sect2->UpdateBounded(oppFirst, oppLast, first);
    this->RemoveSpanRange(first, last);
    sect2->RemoveSpanRange(oppFirst, oppLast);
    first->start_t_ = start1s;
    first->end_t_   = start1e;
    first->ResetBounds(curve_);
    first->coin_start_.SetPerp(curve_, start1s, curve_[0], sect2->curve_);
    first->coin_end_.SetPerp(curve_, start1e, this->PointLast(), sect2->curve_);
    bool   oppMatched = first->coin_start_.PerpT() < first->coin_end_.PerpT();
    double oppStartT =
        first->coin_start_.PerpT() == -1 ? 0 : std::max(0., first->coin_start_.PerpT());
    double oppEndT = first->coin_end_.PerpT() == -1 ? 1 : std::min(1., first->coin_end_.PerpT());
    if (!oppMatched) {
        using std::swap;
        swap(oppStartT, oppEndT);
    }
    oppFirst->start_t_ = oppStartT;
    oppFirst->end_t_   = oppEndT;
    oppFirst->ResetBounds(sect2->curve_);
    this->RemoveCoincident(first, false);
    sect2->RemoveCoincident(oppFirst, true);
    if (deleteEmptySpans) {
        this->DeleteEmptySpans();
        sect2->DeleteEmptySpans();
    }
}

/**
 * @brief Check whether a shared interval covers the requested parameter.
 * @param t Normalized curve parameter.
 * @return True when the parameter belongs to the shared range.
 */
bool TSect::CoincidentHasT(double t) {
    TSpan* test = coincident_;
    while (test) {
        if (Between(test->start_t_, t, test->end_t_)) {
            return true;
        }
        test = test->next_;
    }
    return false;
}

/**
 * @brief Detect a fragment whose controls have coalesced.
 * @return Collapse status, including an error for an inconsistent interval.
 */
int TSect::CheckCollapse() const {
    int          result = 0;
    const TSpan* test   = head_;
    while (test) {
        if (test->collapsed_) {
            ++result;
        }
        test = test->Next();
    }
    return result;
}

/**
 * @brief Calculate the perpendiculars.
 * @param sect2 Subdivision intervals of the second curve.
 * @param first First candidate in traversal order.
 * @param last Final candidate in traversal order.
 */
void TSect::ComputePerpendiculars(TSect* sect2, TSpan* first, TSpan* last) {
    if (!last) {
        return;
    }
    const TCurve& opp   = sect2->curve_;
    TSpan*        work  = first;
    TSpan*        prior = nullptr;
    do {
        if (!work->has_perp_ && !work->collapsed_) {
            if (prior) {
                work->coin_start_ = prior->coin_end_;
            } else {
                work->coin_start_.SetPerp(curve_, work->start_t_, work->PointFirst(), opp);
            }
            if (work->coin_start_.IsMatch()) {
                double perpT = work->coin_start_.PerpT();
                if (sect2->CoincidentHasT(perpT)) {
                    work->coin_start_.Init();
                } else {
                    sect2->AddForPerp(work, perpT);
                }
            }
            work->coin_end_.SetPerp(curve_, work->end_t_, work->PointLast(), opp);
            if (work->coin_end_.IsMatch()) {
                double perpT = work->coin_end_.PerpT();
                if (sect2->CoincidentHasT(perpT)) {
                    work->coin_end_.Init();
                } else {
                    sect2->AddForPerp(work, perpT);
                }
            }
            work->has_perp_ = true;
        }
        if (work == last) {
            break;
        }
        prior = work;
        work  = work->next_;

    } while (true);
}

/**
 * @brief Count adjacent surviving intervals before the first gap.
 * @param first First candidate in traversal order.
 * @param lastPtr Receives the final node in the chain.
 * @return Length of the contiguous run.
 */
int TSect::CountConsecutiveSpans(TSpan* first, TSpan** lastPtr) const {
    int    consecutive = 1;
    TSpan* last        = first;
    do {
        TSpan* next = last->next_;
        if (!next) {
            break;
        }
        if (next->start_t_ > last->end_t_) {
            break;
        }
        ++consecutive;
        last = next;
    } while (true);
    *lastPtr = last;
    return consecutive;
}

/**
 * @brief Check for a surviving candidate on the other curve.
 * @param span Split interval under consideration.
 * @return True when an opposite interval still overlaps these bounds.
 */
bool TSect::HasBounded(const TSpan* span) const {
    const TSpan* test = head_;
    if (!test) {
        return false;
    }
    do {
        if (test->FindOppSpan(span)) {
            return true;
        }
    } while ((test = test->Next()));
    return false;
}

/**
 * @brief Recycle intervals with no remaining opposite candidates.
 * @return True when the remaining chain is usable for further refinement.
 */
bool TSect::DeleteEmptySpans() {
    TSpan* test;
    TSpan* next        = head_;
    int    safetyHatch = 1000;
    while ((test = next)) {
        next = test->next_;
        if (!test->bounded_) {
            if (!this->RemoveSpan(test)) {
                return false;
            }
        }
        if (--safetyHatch < 0) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Transfer confirmed overlaps out of the refinement queue.
 * @param sect2 Subdivision intervals of the second curve.
 * @param first First candidate in traversal order.
 * @param last Final candidate in traversal order.
 * @param result Destination for the selected candidate.
 * @return True when the overlap can be isolated from the remaining intervals.
 */
bool TSect::ExtractCoincident(TSect* sect2, TSpan* first, TSpan* last, TSpan** result) {
    first = FindCoincidentRun(first, &last);
    if (!first || !last) {
        *result = nullptr;
        return true;
    }

    /*
     * march outwards to find limit of coincidence from here to previous and next spans
     */
    double startT    = first->start_t_;
    double oppStartT = 0;
    double oppEndT   = 0;
    TSpan* prev      = first->prev_;

    TSpan* oppFirst = first->FindOppT(first->coin_start_.PerpT());

    bool   oppMatched = first->coin_start_.PerpT() < first->coin_end_.PerpT();
    double coinStart;

    TSpan* cutFirst;
    if (prev && prev->end_t_ == startT &&
        this->BinarySearchCoin(
            sect2, startT, prev->start_t_ - startT, &coinStart, &oppStartT, &oppFirst) &&
        prev->start_t_ < coinStart && coinStart < startT && (cutFirst = prev->OppT(oppStartT))) {
        oppFirst = cutFirst;
        first    = this->AddSplitAt(prev, coinStart);
        first->MarkCoincident();
        prev->coin_end_.MarkCoincident();
        if (oppFirst->start_t_ < oppStartT && oppStartT < oppFirst->end_t_) {
            TSpan* oppHalf = sect2->AddSplitAt(oppFirst, oppStartT);
            if (oppMatched) {
                oppFirst->coin_end_.MarkCoincident();
                oppHalf->MarkCoincident();
                oppFirst = oppHalf;
            } else {
                oppFirst->MarkCoincident();
                oppHalf->coin_start_.MarkCoincident();
            }
        }
    } else {
        if (!oppFirst) {
            return false;
        }
    }
    TSpan* oppLast;

    oppLast = last->FindOppT(last->coin_end_.PerpT());

    if (!oppMatched) {
        using std::swap;
        swap(oppFirst, oppLast);
        swap(oppStartT, oppEndT);
    }

    if (!oppFirst) {
        *result = nullptr;
        return true;
    }

    if (!oppLast) {
        *result = nullptr;
        return true;
    }

    /*
     * reduce coincident runs to single entries
     */
    bool deleteEmptySpans = this->UpdateBounded(first, last, oppFirst);
    deleteEmptySpans |= sect2->UpdateBounded(oppFirst, oppLast, first);
    this->RemoveSpanRange(first, last);
    sect2->RemoveSpanRange(oppFirst, oppLast);
    first->end_t_ = last->end_t_;
    first->ResetBounds(this->curve_);
    first->coin_start_.SetPerp(curve_, first->start_t_, first->PointFirst(), sect2->curve_);
    first->coin_end_.SetPerp(curve_, first->end_t_, first->PointLast(), sect2->curve_);
    oppStartT = first->coin_start_.PerpT();
    oppEndT   = first->coin_end_.PerpT();
    if (Between(0, oppStartT, 1) && Between(0, oppEndT, 1)) {
        if (!oppMatched) {
            using std::swap;
            swap(oppStartT, oppEndT);
        }
        oppFirst->start_t_ = oppStartT;
        oppFirst->end_t_   = oppEndT;
        oppFirst->ResetBounds(sect2->curve_);
    }
    last = first->next_;
    if (!this->RemoveCoincident(first, false)) {
        return false;
    }
    if (!sect2->RemoveCoincident(oppFirst, true)) {
        return false;
    }
    if (deleteEmptySpans) {
        if (!this->DeleteEmptySpans() || !sect2->DeleteEmptySpans()) {
            *result = nullptr;
            return false;
        }
    }
    *result = last && !last->deleted_ && head_ && sect2->head_ ? last : nullptr;
    return true;
}

/**
 * @brief Locate the coincident run.
 * @param first First candidate in traversal order.
 * @param lastPtr Receives the final node in the chain.
 * @return Borrowed tspan within the current operation.
 */
TSpan* TSect::FindCoincidentRun(TSpan* first, TSpan** lastPtr) {
    TSpan* work          = first;
    TSpan* lastCandidate = nullptr;
    first                = nullptr;

    /*
     * find the first fully coincident span
     */
    do {
        if (work->coin_start_.IsMatch()) {
            if (!work->coin_end_.IsMatch()) {
                break;
            }
            lastCandidate = work;
            if (!first) {
                first = work;
            }
        } else if (first && work->collapsed_) {
            *lastPtr = lastCandidate;
            return first;
        } else {
            lastCandidate = nullptr;
        }
        if (work == *lastPtr) {
            return first;
        }
        work = work->next_;
        if (!work) {
            return nullptr;
        }
    } while (true);
    if (lastCandidate) {
        *lastPtr = lastCandidate;
    }
    return first;
}

/**
 * @brief Test for a nonempty overlap before further refinement.
 * @param span Split interval under consideration.
 * @param opp Corresponding geometry on the other side of the contact.
 * @param oppSpan Interval on the opposite segment.
 * @param oppResult Corresponding result on the other operand.
 * @return Number of accepted contacts.
 */
int TSect::Intersects(TSpan* span, TSect* opp, TSpan* oppSpan, int* oppResult) {
    bool spanStart, oppStart;
    int  hullResult = span->HullsIntersect(oppSpan, &spanStart, &oppStart);
    if (hullResult >= 0) {
        /*
         * hulls have one point in common
         */
        if (hullResult == 2) {
            if (!span->bounded_ || !span->bounded_->next_) {
                if (spanStart) {
                    span->end_t_ = span->start_t_;
                } else {
                    span->start_t_ = span->end_t_;
                }
            } else {
                hullResult = 1;
            }
            if (!oppSpan->bounded_ || !oppSpan->bounded_->next_) {
                if (oppSpan->bounded_ && oppSpan->bounded_->bounded_ != span) {
                    return 0;
                }
                if (oppStart) {
                    oppSpan->end_t_ = oppSpan->start_t_;
                } else {
                    oppSpan->start_t_ = oppSpan->end_t_;
                }
                *oppResult = 2;
            } else {
                *oppResult = 1;
            }
        } else {
            *oppResult = 1;
        }
        return hullResult;
    }
    if (span->is_line_ && oppSpan->is_line_) {
        Intersections i;
        int           sects = this->LinesIntersect(span, opp, oppSpan, &i);
        if (sects == 2) {
            return *oppResult = 1;
        }
        if (!sects) {
            return -1;
        }
        this->RemovedEndCheck(span);
        span->start_t_ = span->end_t_ = i[0][0];
        opp->RemovedEndCheck(oppSpan);
        oppSpan->start_t_ = oppSpan->end_t_ = i[1][0];
        return *oppResult                   = 2;
    }
    if (span->is_linear_ || oppSpan->is_linear_) {
        return *oppResult = (int)span->LinearsIntersect(oppSpan);
    }
    return *oppResult = 1;
}

/**
 * @brief Locate tangent directions parallel to the endpoint chord.
 * @param thisLine Directed line for the current fragment.
 * @param opp Corresponding geometry on the other side of the contact.
 * @return True when a parallel tangent was located.
 */
template <typename TCurve>
static bool ParallelToChord(const DLine& thisLine, const TCurve& opp) {
    if (!opp.IsConic()) {
        /*
         * FIXME : breaks a lot of stuff now
         */
        return false;
    }
    int   finds = 0;
    DLine thisPerp;
    thisPerp.pts_[0].x_ = thisLine.pts_[1].x_ + (thisLine.pts_[1].y_ - thisLine.pts_[0].y_);
    thisPerp.pts_[0].y_ = thisLine.pts_[1].y_ + (thisLine.pts_[0].x_ - thisLine.pts_[1].x_);
    thisPerp.pts_[1]    = thisLine.pts_[1];
    Intersections perpRayI;
    perpRayI.IntersectRay(opp, thisPerp);
    for (int pIndex = 0; pIndex < perpRayI.Used(); ++pIndex) {
        finds += perpRayI.Pt(pIndex).ApproximatelyEqual(thisPerp.pts_[1]);
    }
    thisPerp.pts_[1].x_ = thisLine.pts_[0].x_ + (thisLine.pts_[1].y_ - thisLine.pts_[0].y_);
    thisPerp.pts_[1].y_ = thisLine.pts_[0].y_ + (thisLine.pts_[0].x_ - thisLine.pts_[1].x_);
    thisPerp.pts_[0]    = thisLine.pts_[0];
    perpRayI.IntersectRay(opp, thisPerp);
    for (int pIndex = 0; pIndex < perpRayI.Used(); ++pIndex) {
        finds += perpRayI.Pt(pIndex).ApproximatelyEqual(thisPerp.pts_[0]);
    }
    return finds >= 2;
}

/*
 * while the intersection points are sufficiently far apart:
 * construct the tangent lines from the intersections
 * find the point where the tangent line intersects the opposite curve
 */

/**
 * @brief Classify the crossing of the two directed lines.
 * @param span Split interval under consideration.
 * @param opp Corresponding geometry on the other side of the contact.
 * @param oppSpan Interval on the opposite segment.
 * @param i Receives positions and matching curve parameters.
 * @return Number of accepted contacts.
 */
int TSect::LinesIntersect(TSpan* span, TSect* opp, TSpan* oppSpan, Intersections* i) {
    Intersections thisRayI;
    Intersections oppRayI;
    DLine         thisLine = {
        {span->PointFirst(), span->PointLast()}
    };
    DLine oppLine = {
        {oppSpan->PointFirst(), oppSpan->PointLast()}
    };
    int    loopCount  = 0;
    double bestDistSq = DBL_MAX;
    if (!thisRayI.IntersectRay(opp->curve_, thisLine)) {
        return 0;
    }
    if (!oppRayI.IntersectRay(this->curve_, oppLine)) {
        return 0;
    }

    /*
     * if the ends of each line intersect the opposite curve, the lines are coincident
     */
    if (thisRayI.Used() > 1) {
        int ptMatches = 0;
        for (int tIndex = 0; tIndex < thisRayI.Used(); ++tIndex) {
            for (int lIndex = 0; lIndex < (int)std::size(thisLine.pts_); ++lIndex) {
                ptMatches += thisRayI.Pt(tIndex).ApproximatelyEqual(thisLine.pts_[lIndex]);
            }
        }
        if (ptMatches == 2 || ParallelToChord(thisLine, opp->curve_)) {
            return 2;
        }
    }
    if (oppRayI.Used() > 1) {
        int ptMatches = 0;
        for (int oIndex = 0; oIndex < oppRayI.Used(); ++oIndex) {
            for (int lIndex = 0; lIndex < (int)std::size(oppLine.pts_); ++lIndex) {
                ptMatches += oppRayI.Pt(oIndex).ApproximatelyEqual(oppLine.pts_[lIndex]);
            }
        }
        if (ptMatches == 2 || ParallelToChord(oppLine, this->curve_)) {
            return 2;
        }
    }
    do {
        /*
         * pick the closest pair of points
         */
        double closest       = DBL_MAX;
        int    closeIndex    = 0;
        int    oppCloseIndex = 0;
        for (int index = 0; index < oppRayI.Used(); ++index) {
            if (!RoughlyBetween(span->start_t_, oppRayI[0][index], span->end_t_)) {
                continue;
            }
            for (int oIndex = 0; oIndex < thisRayI.Used(); ++oIndex) {
                if (!RoughlyBetween(oppSpan->start_t_, thisRayI[0][oIndex], oppSpan->end_t_)) {
                    continue;
                }
                double distSq = thisRayI.Pt(index).DistanceSquared(oppRayI.Pt(oIndex));
                if (closest > distSq) {
                    closest       = distSq;
                    closeIndex    = index;
                    oppCloseIndex = oIndex;
                }
            }
        }
        if (closest == DBL_MAX) {
            break;
        }
        const DoublePoint& oppIPt = thisRayI.Pt(oppCloseIndex);
        const DoublePoint& iPt    = oppRayI.Pt(closeIndex);
        if (Between(span->start_t_, oppRayI[0][closeIndex], span->end_t_) &&
            Between(oppSpan->start_t_, thisRayI[0][oppCloseIndex], oppSpan->end_t_) &&
            oppIPt.ApproximatelyEqual(iPt)) {
            i->Merge(oppRayI, closeIndex, thisRayI, oppCloseIndex);
            return i->Used();
        }
        double distSq = oppIPt.DistanceSquared(iPt);
        if (bestDistSq < distSq || ++loopCount > 5) {
            return 0;
        }
        bestDistSq      = distSq;
        double oppStart = oppRayI[0][closeIndex];
        thisLine[0]     = curve_.PtAtT(oppStart);
        thisLine[1]     = thisLine[0] + curve_.DxdyAtT(oppStart);
        if (!thisRayI.IntersectRay(opp->curve_, thisLine)) {
            break;
        }
        double start = thisRayI[0][oppCloseIndex];
        oppLine[0]   = opp->curve_.PtAtT(start);
        oppLine[1]   = oppLine[0] + opp->curve_.DxdyAtT(start);
        if (!oppRayI.IntersectRay(this->curve_, oppLine)) {
            break;
        }
    } while (true);

    /*
     * convergence may fail if the curves are nearly coincident
     */
    TCoincident oCoinS, oCoinE;
    oCoinS.SetPerp(opp->curve_, oppSpan->start_t_, oppSpan->PointFirst(), curve_);
    oCoinE.SetPerp(opp->curve_, oppSpan->end_t_, oppSpan->PointLast(), curve_);
    double tStart = oCoinS.PerpT();
    double tEnd   = oCoinE.PerpT();
    bool   swap   = tStart > tEnd;
    if (swap) {
        using std::swap;
        swap(tStart, tEnd);
    }
    tStart = std::max(tStart, span->start_t_);
    tEnd   = std::min(tEnd, span->end_t_);
    if (tStart > tEnd) {
        return 0;
    }
    DoubleVector perpS, perpE;
    if (tStart == span->start_t_) {
        TCoincident coinS;
        coinS.SetPerp(curve_, span->start_t_, span->PointFirst(), opp->curve_);
        perpS = span->PointFirst() - coinS.PerpPt();
    } else if (swap) {
        perpS = oCoinE.PerpPt() - oppSpan->PointLast();
    } else {
        perpS = oCoinS.PerpPt() - oppSpan->PointFirst();
    }
    if (tEnd == span->end_t_) {
        TCoincident coinE;
        coinE.SetPerp(curve_, span->end_t_, span->PointLast(), opp->curve_);
        perpE = span->PointLast() - coinE.PerpPt();
    } else if (swap) {
        perpE = oCoinS.PerpPt() - oppSpan->PointFirst();
    } else {
        perpE = oCoinE.PerpPt() - oppSpan->PointLast();
    }
    if (perpS.Dot(perpE) >= 0) {
        return 0;
    }
    TCoincident coinW;
    double      workT = tStart;
    double      tStep = tEnd - tStart;
    DoublePoint workPt;
    do {
        tStep *= 0.5;
        if (PreciselyZero(tStep)) {
            return 0;
        }
        workT += tStep;
        workPt = curve_.PtAtT(workT);
        coinW.SetPerp(curve_, workT, workPt, opp->curve_);
        double perpT = coinW.PerpT();
        if (coinW.IsMatch() ? !Between(oppSpan->start_t_, perpT, oppSpan->end_t_) : perpT < 0) {
            continue;
        }
        DoubleVector perpW = workPt - coinW.PerpPt();
        if ((perpS.Dot(perpW) >= 0) == (tStep < 0)) {
            tStep = -tStep;
        }
        if (workPt.ApproximatelyEqual(coinW.PerpPt())) {
            break;
        }
    } while (true);
    double oppTTest = coinW.PerpT();
    if (!opp->head_->Contains(oppTTest)) {
        return 0;
    }
    i->SetMax(1);
    i->Insert(workT, oppTTest, workPt);
    return 1;
}

/**
 * @brief Remove references to a detached split location.
 * @param span Split interval under consideration.
 * @return True when the retired interval could be unlinked.
 */
bool TSect::MarkSpanGone(TSpan* span) {
    if (--active_count_ < 0) {
        return false;
    }
    span->next_ = deleted_;
    deleted_    = span;

    span->deleted_ = true;
    return true;
}

/**
 * @brief Determine orientation from the order of paired contacts.
 * @param t Normalized curve parameter.
 * @param sect2 Subdivision intervals of the second curve.
 * @param t2 Second curve parameter.
 * @return True when the paired intervals have consistent directions.
 */
bool TSect::MatchedDirection(double t, const TSect* sect2, double t2) const {
    DoubleVector dxdy  = this->curve_.DxdyAtT(t);
    DoubleVector dxdy2 = sect2->curve_.DxdyAtT(t2);
    return dxdy.Dot(dxdy2) >= 0;
}

/**
 * @brief Verify the direction inferred from matching endpoint projections.
 * @param t Normalized curve parameter.
 * @param sect2 Subdivision intervals of the second curve.
 * @param t2 Second curve parameter.
 * @param calcMatched Whether a matching direction has already been established.
 * @param oppMatched Matching location on the opposite curve.
 */
void TSect::MatchedDirCheck(
    double       t,
    const TSect* sect2,
    double       t2,
    bool*        calcMatched,
    bool*        oppMatched) const {
    if (!*calcMatched) {
        *oppMatched  = this->MatchedDirection(t, sect2, t2);
        *calcMatched = true;
    }
}

/**
 * @brief Coalesce duplicate ranges in the overlap registry.
 * @param sect2 Subdivision intervals of the second curve.
 */
void TSect::MergeCoincidence(TSect* sect2) {
    double smallLimit = 0;
    do {
        /*
         * find the smallest unprocessed span
         */
        TSpan* smaller = nullptr;
        TSpan* test    = coincident_;
        do {
            if (!test) {
                return;
            }
            if (test->start_t_ < smallLimit) {
                continue;
            }
            if (smaller && smaller->end_t_ < test->start_t_) {
                continue;
            }
            smaller = test;
        } while ((test = test->next_));
        if (!smaller) {
            return;
        }
        smallLimit = smaller->end_t_;

        /*
         * find next larger span
         */
        TSpan* prior       = nullptr;
        TSpan* larger      = nullptr;
        TSpan* largerPrior = nullptr;
        test               = coincident_;
        do {
            if (test->start_t_ < smaller->end_t_) {
                continue;
            }

            if (larger && larger->start_t_ < test->start_t_) {
                continue;
            }
            largerPrior = prior;
            larger      = test;
        } while ((void)(prior = test), (test = test->next_));
        if (!larger) {
            continue;
        }

        /*
         * check middle t value to see if it is coincident as well
         */
        double      midT  = (smaller->end_t_ + larger->start_t_) / 2;
        DoublePoint midPt = curve_.PtAtT(midT);
        TCoincident coin;
        coin.SetPerp(curve_, midT, midPt, sect2->curve_);
        if (coin.IsMatch()) {
            smaller->end_t_    = larger->end_t_;
            smaller->coin_end_ = larger->coin_end_;
            if (largerPrior) {
                largerPrior->next_ = larger->next_;
            } else {
                coincident_ = larger->next_;
            }
        }
    } while (true);
}

/**
 * @brief Read the previous link in traversal order.
 * @param span Split interval under consideration.
 * @return Borrowed previous link in traversal order within this operation.
 */
TSpan* TSect::Prev(TSpan* span) const {
    TSpan* result = nullptr;
    TSpan* test   = head_;
    while (span != test) {
        result = test;
        test   = test->next_;
    }
    return result;
}

/**
 * @brief Recheck collapsed fragments after recovering discarded candidates.
 */
void TSect::RecoverCheckCollapse() {
    TSpan* deleted = deleted_;
    while (deleted) {
        TSpan* delNext = deleted->next_;
        if (deleted->collapsed_) {
            TSpan** spanPtr = &head_;
            while (*spanPtr && (*spanPtr)->end_t_ <= deleted->start_t_) {
                spanPtr = &(*spanPtr)->next_;
            }
            deleted->next_ = *spanPtr;
            *spanPtr       = deleted;
        }
        deleted = delNext;
    }
}

/**
 * @brief Retain the selected candidate and eliminate its alternatives.
 * @param keep Interval to retain while discarding alternatives.
 * @param span Split interval under consideration.
 * @param opp Corresponding geometry on the other side of the contact.
 */
void TSect::RemoveAllBut(const TSpan* keep, TSpan* span, TSect* opp) {
    const TSpanBounded* testBounded = span->bounded_;
    while (testBounded) {
        TSpan*              bounded = testBounded->bounded_;
        const TSpanBounded* next    = testBounded->next_;

        /*
         * may have been deleted when opp did 'remove all but'
         */
        if (bounded != keep && !bounded->deleted_) {
            (span->RemoveBounded(bounded));
            if (bounded->RemoveBounded(span)) {
                opp->RemoveSpan(bounded);
            }
        }
        testBounded = next;
    }
}

/**
 * @brief Reject pairs separated by the perpendicular projection test.
 * @param opp Corresponding geometry on the other side of the contact.
 * @return True when projection excludes the candidate.
 */
bool TSect::RemoveByPerpendicular(TSect* opp) {
    TSpan* test = head_;
    TSpan* next;
    do {
        next = test->next_;
        if (test->coin_start_.PerpT() < 0 || test->coin_end_.PerpT() < 0) {
            continue;
        }
        DoubleVector startV = test->coin_start_.PerpPt() - test->PointFirst();
        DoubleVector endV   = test->coin_end_.PerpPt() - test->PointLast();
        if (startV.Dot(endV) <= 0) {
            continue;
        }
        if (!this->RemoveSpans(test, opp)) {
            return false;
        }
    } while ((test = next));
    return true;
}

/**
 * @brief Move confirmed overlaps out of the refinement list.
 * @param span Split interval under consideration.
 * @param isBetween Whether the candidate lies between the endpoints.
 * @return True when the shared interval could be detached.
 */
bool TSect::RemoveCoincident(TSpan* span, bool isBetween) {
    if (!this->UnlinkSpan(span)) {
        return false;
    }
    if (isBetween || Between(0, span->coin_start_.PerpT(), 1)) {
        --active_count_;
        span->next_ = coincident_;
        coincident_ = span;
    } else {
        this->MarkSpanGone(span);
    }
    return true;
}

/**
 * @brief Test whether pruning excluded an original endpoint.
 * @param span Split interval under consideration.
 */
void TSect::RemovedEndCheck(TSpan* span) {
    if (!span->start_t_) {
        removed_start_t_ = true;
    }
    if (1 == span->end_t_) {
        removed_end_t_ = true;
    }
}

/**
 * @brief Remove the incident interval.
 * @param span Split interval under consideration.
 * @return True when the interval could be detached.
 */
bool TSect::RemoveSpan(TSpan* span) {
    this->RemovedEndCheck(span);
    if (!this->UnlinkSpan(span)) {
        return false;
    }
    return this->MarkSpanGone(span);
}

/**
 * @brief Remove the span range.
 * @param first First candidate in traversal order.
 * @param last Final candidate in traversal order.
 */
void TSect::RemoveSpanRange(TSpan* first, TSpan* last) {
    if (first == last) {
        return;
    }
    TSpan* span = first;

    TSpan* final = last->next_;
    TSpan* next  = span->next_;
    while ((span = next) && span != final) {
        next = span->next_;
        this->MarkSpanGone(span);
    }
    if (final) {
        final->prev_ = first;
    }
    first->next_ = final;

    /*
     * world may not be ready for validation here
     */
}

/**
 * @brief Remove the spans.
 * @param span Split interval under consideration.
 * @param opp Corresponding geometry on the other side of the contact.
 * @return True when the range was pruned successfully.
 */
bool TSect::RemoveSpans(TSpan* span, TSect* opp) {
    TSpanBounded* bounded = span->bounded_;
    while (bounded) {
        TSpan*        spanBounded = bounded->bounded_;
        TSpanBounded* next        = bounded->next_;

        /*
         * shuffles last into position 0
         */
        if (span->RemoveBounded(spanBounded)) {
            this->RemoveSpan(span);
        }
        if (spanBounded->RemoveBounded(span)) {
            opp->RemoveSpan(spanBounded);
        }
        if (span->deleted_ && opp->HasBounded(span)) {
            return false;
        }
        bounded = next;
    }
    return true;
}

/**
 * @brief Locate the interval containing the requested parameter.
 * @param t Normalized curve parameter.
 * @param priorSpan Interval preceding the current location.
 * @return Borrowed tspan within the current operation.
 */
TSpan* TSect::SpanAtT(double t, TSpan** priorSpan) {
    TSpan* test = head_;
    TSpan* prev = nullptr;
    while (test && test->end_t_ < t) {
        prev = test;
        test = test->next_;
    }
    *priorSpan = prev;
    return test && test->start_t_ <= t ? test : nullptr;
}

/**
 * @brief Read the last node in traversal order.
 * @return Borrowed last node in traversal order within this operation.
 */
TSpan* TSect::Tail() {
    TSpan* result    = head_;
    TSpan* next      = head_;
    int    safetyNet = 100000;
    while ((next = next->next_)) {
        if (!--safetyNet) {
            return nullptr;
        }
        if (next->end_t_ > result->end_t_) {
            result = next;
        }
    }
    return result;
}

/*
 * Each span has a range of opposite spans it intersects. After the span is split in two,
 *     adjust the range to its new size
 */

/**
 * @brief Prune parameter intervals whose hulls cannot meet.
 * @param span Split interval under consideration.
 * @param opp Corresponding geometry on the other side of the contact.
 * @return True when the range was successfully refined.
 */
bool TSect::Trim(TSpan* span, TSect* opp) {
    if (!span->InitBounds(curve_)) {
        return false;
    }
    const TSpanBounded* testBounded = span->bounded_;
    while (testBounded) {
        TSpan*              test = testBounded->bounded_;
        const TSpanBounded* next = testBounded->next_;
        int                 oppSects, sects = this->Intersects(span, opp, test, &oppSects);
        if (sects >= 1) {
            if (oppSects == 2) {
                test->InitBounds(opp->curve_);
                opp->RemoveAllBut(span, test, this);
            }
            if (sects == 2) {
                span->InitBounds(curve_);
                this->RemoveAllBut(test, span, opp);
                return true;
            }
        } else {
            if (span->RemoveBounded(test)) {
                this->RemoveSpan(span);
            }
            if (test->RemoveBounded(span)) {
                opp->RemoveSpan(test);
            }
        }
        testBounded = next;
    }
    return true;
}

/**
 * @brief Detach a split interval while retaining neighboring links.
 * @param span Split interval under consideration.
 * @return True when the remaining intervals form a consistent chain.
 */
bool TSect::UnlinkSpan(TSpan* span) {
    TSpan* prev = span->prev_;
    TSpan* next = span->next_;
    if (prev) {
        prev->next_ = next;
        if (next) {
            next->prev_ = prev;
            if (next->start_t_ > next->end_t_) {
                return false;
            }

            /*
             * world may not be ready for validate here
             */
        }
    } else {
        head_ = next;
        if (next) {
            next->prev_ = nullptr;
        }
    }
    return true;
}

/**
 * @brief Refresh the surviving interval pairs after subdivision.
 * @param first First candidate in traversal order.
 * @param last Final candidate in traversal order.
 * @param oppFirst Whether the opposite segment precedes the primary one.
 * @return True when the surviving interval pairs were updated.
 */
bool TSect::UpdateBounded(TSpan* first, TSpan* last, TSpan* oppFirst) {
    TSpan*       test       = first;
    const TSpan* final      = last->Next();
    bool         deleteSpan = false;
    do {
        deleteSpan |= test->RemoveAllBounded();
    } while ((test = test->next_) != final && test);
    first->bounded_ = nullptr;
    first->AddBounded(oppFirst, &heap_);

    /*
     * cannot call validate until remove span range is called
     */
    return deleteSpan;
}

/**
 * @brief Compare endpoints before specializing a degenerate curve.
 * @param sect1 Active intervals of the first curve.
 * @param sect2 Subdivision intervals of the second curve.
 * @param intersections Destination for matching parameters and coordinates.
 * @return Endpoint equality classification.
 */
int TSect::EndsEqual(const TSect* sect1, const TSect* sect2, Intersections* intersections) {
    int zeroOneSet = 0;
    if (sect1->curve_[0] == sect2->curve_[0]) {
        zeroOneSet |= ZERO_S1_SET | ZERO_S2_SET;
        intersections->Insert(0, 0, sect1->curve_[0]);
    }
    if (sect1->curve_[0] == sect2->PointLast()) {
        zeroOneSet |= ZERO_S1_SET | ONE_S2_SET;
        intersections->Insert(0, 1, sect1->curve_[0]);
    }
    if (sect1->PointLast() == sect2->curve_[0]) {
        zeroOneSet |= ONE_S1_SET | ZERO_S2_SET;
        intersections->Insert(1, 0, sect1->PointLast());
    }
    if (sect1->PointLast() == sect2->PointLast()) {
        zeroOneSet |= ONE_S1_SET | ONE_S2_SET;
        intersections->Insert(1, 1, sect1->PointLast());
    }

    /*
     * check for zero
     */
    if (!(zeroOneSet & (ZERO_S1_SET | ZERO_S2_SET)) &&
        sect1->curve_[0].ApproximatelyEqual(sect2->curve_[0])) {
        zeroOneSet |= ZERO_S1_SET | ZERO_S2_SET;
        intersections->InsertNear(0, 0, sect1->curve_[0], sect2->curve_[0]);
    }
    if (!(zeroOneSet & (ZERO_S1_SET | ONE_S2_SET)) &&
        sect1->curve_[0].ApproximatelyEqual(sect2->PointLast())) {
        zeroOneSet |= ZERO_S1_SET | ONE_S2_SET;
        intersections->InsertNear(0, 1, sect1->curve_[0], sect2->PointLast());
    }

    /*
     * check for one
     */
    if (!(zeroOneSet & (ONE_S1_SET | ZERO_S2_SET)) &&
        sect1->PointLast().ApproximatelyEqual(sect2->curve_[0])) {
        zeroOneSet |= ONE_S1_SET | ZERO_S2_SET;
        intersections->InsertNear(1, 0, sect1->PointLast(), sect2->curve_[0]);
    }
    if (!(zeroOneSet & (ONE_S1_SET | ONE_S2_SET)) &&
        sect1->PointLast().ApproximatelyEqual(sect2->PointLast())) {
        zeroOneSet |= ONE_S1_SET | ONE_S2_SET;
        intersections->InsertNear(1, 1, sect1->PointLast(), sect2->PointLast());
    }
    return zeroOneSet;
}

/**
 * @brief Groups nearby surviving intervals before emitting intersection parameters.
 */
struct ClosestSect {
    /**
     * @brief Start a group of neighboring contact candidates.
     */
    ClosestSect() : used_(0) {
        closest_.AppendDefault().Reset();
    }

    /**
     * @brief Search for a matching entry among live candidates.
     * @param span1 First interval of the pair.
     * @param span2 Second interval of the pair.
     * @return True when a corresponding entry exists.
     */
    bool Find(const TSpan* span1, const TSpan* span2) {
        ClosestRecord* record = &closest_[used_];
        record->FindEnd(span1, span2, 0, 0);
        record->FindEnd(span1, span2, 0, span2->Part().PointLast());
        record->FindEnd(span1, span2, span1->Part().PointLast(), 0);
        record->FindEnd(span1, span2, span1->Part().PointLast(), span2->Part().PointLast());
        if (record->closest_ == FLT_MAX) {
            return false;
        }
        for (int index = 0; index < used_; ++index) {
            ClosestRecord* test = &closest_[index];
            if (test->MatesWith(*record)) {
                if (test->closest_ > record->closest_) {
                    test->Merge(*record);
                }
                test->Update(*record);
                record->Reset();
                return false;
            }
        }
        ++used_;
        closest_.AppendDefault().Reset();
        return true;
    }

    /**
     * @brief Complete pending connections before traversal.
     * @param intersections Destination for matching parameters and coordinates.
     */
    void Finish(Intersections* intersections) const {
        STArray<DCubic::max_intersections_ * 3, const ClosestRecord*, true> closestPtrs;
        for (int index = 0; index < used_; ++index) {
            closestPtrs.push_back(&closest_[index]);
        }
        TQSort<const ClosestRecord>(closestPtrs.begin(), closestPtrs.end());
        for (int index = 0; index < used_; ++index) {
            const ClosestRecord* test = closestPtrs[index];
            test->AddIntersection(intersections);
        }
    }

    /*
     * this is oversized so that an extra records can merge into final one
     */

    /**
     * @brief Candidate with the smallest recorded separation.
     */
    STArray<DCubic::max_intersections_ * 2, ClosestRecord, true> closest_;

    /**
     * @brief Number of occupied contact slots.
     */
    int used_;
};

/*
 * returns true if the rect is too small to consider
 */

/**
 * @brief Refine a bracket on the curve by successive bisection.
 * @param sect1 Active intervals of the first curve.
 * @param sect2 Subdivision intervals of the second curve.
 * @param intersections Destination for matching parameters and coordinates.
 */
void TSect::BinarySearch(TSect* sect1, TSect* sect2, Intersections* intersections) {
    intersections->Reset();

    /*
     * give extra for slop
     */
    intersections->SetMax(sect1->curve_.MaxIntersections() + 4);
    TSpan* span1 = sect1->head_;
    TSpan* span2 = sect2->head_;
    int    oppSect, sect = sect1->Intersects(span1, sect2, span2, &oppSect);
    if (!sect) {
        return;
    }
    if (sect == 2 && oppSect == 2) {
        (void)EndsEqual(sect1, sect2, intersections);
        return;
    }
    span1->AddBounded(span2, &sect1->heap_);
    span2->AddBounded(span1, &sect2->heap_);
    const int kMaxCoinLoopCount = 8;
    int       coinLoopCount     = kMaxCoinLoopCount;
    double    start1s           = 0;
    double    start1e           = 0;
    do {
        /*
         * find the largest bounds
         */
        TSpan* largest1 = sect1->BoundsMax();
        if (!largest1) {
            if (sect1->hung_) {
                return;
            }
            break;
        }
        TSpan* largest2 = sect2->BoundsMax();

        /*
         * split it
         */
        if (!largest2 || (largest1 && (largest1->bounds_max_ > largest2->bounds_max_ ||
                                       (!largest1->collapsed_ && largest2->collapsed_)))) {
            if (sect2->hung_) {
                return;
            }
            if (largest1->collapsed_) {
                break;
            }
            sect1->ResetRemovedEnds();
            sect2->ResetRemovedEnds();

            /*
             * trim parts that don't intersect the opposite
             */
            TSpan* half1 = sect1->AddOne();

            if (!half1->Split(largest1, &sect1->heap_)) {
                break;
            }
            if (!sect1->Trim(largest1, sect2)) {
                return;
            }
            if (!sect1->Trim(half1, sect2)) {
                return;
            }
        } else {
            if (largest2->collapsed_) {
                break;
            }
            sect1->ResetRemovedEnds();
            sect2->ResetRemovedEnds();

            /*
             * trim parts that don't intersect the opposite
             */
            TSpan* half2 = sect2->AddOne();

            if (!half2->Split(largest2, &sect2->heap_)) {
                break;
            }
            if (!sect2->Trim(largest2, sect1)) {
                return;
            }
            if (!sect2->Trim(half2, sect1)) {
                return;
            }
        }

        /*
         * if there are 9 or more continuous spans on both sects, suspect coincidence
         */
        if (sect1->active_count_ >= 9 && sect2->active_count_ >= 9) {
            if (coinLoopCount == kMaxCoinLoopCount) {
                start1s = sect1->head_->start_t_;
                start1e = sect1->Tail()->end_t_;
            }
            if (!sect1->CoincidentCheck(sect2)) {
                return;
            }
            if (!--coinLoopCount && sect1->head_ && sect2->head_) {
                /*
                 * All known working cases resolve in two tries. Sadly, cubicConicTests[0]
                 *                    gets stuck in a loop. It adds an extension to allow a
                 * coincident end perpendicular to track its intersection in the opposite curve.
                 * However, the bounding box of the extension does not intersect the original curve,
                 *                    so the extension is discarded, only to be added again the next
                 * time around.
                 */
                sect1->CoincidentForce(sect2, start1s, start1e);
            }
        }
        if (sect1->active_count_ >= 9 && sect2->active_count_ >= 9) {
            if (!sect1->head_) {
                return;
            }
            sect1->ComputePerpendiculars(sect2, sect1->head_, sect1->Tail());
            if (!sect2->head_) {
                return;
            }
            sect2->ComputePerpendiculars(sect1, sect2->head_, sect2->Tail());
            if (!sect1->RemoveByPerpendicular(sect2)) {
                return;
            }
            if (sect1->CheckCollapse() > sect1->curve_.MaxIntersections()) {
                break;
            }
        }
        if (!sect1->head_ || !sect2->head_) {
            break;
        }
    } while (true);
    TSpan* coincident = sect1->coincident_;
    if (coincident) {
        /*
         * if there is more than one coincident span, check loosely to see if they should be joined
         */
        if (coincident->next_) {
            sect1->MergeCoincidence(sect2);
            coincident = sect1->coincident_;
        }

        do {
            if (!coincident) {
                return;
            }
            if (!coincident->coin_start_.IsMatch()) {
                continue;
            }
            if (!coincident->coin_end_.IsMatch()) {
                continue;
            }
            double perpT = coincident->coin_start_.PerpT();
            if (perpT < 0) {
                return;
            }
            int index = intersections->InsertCoincident(
                coincident->start_t_, perpT, coincident->PointFirst());
            if ((intersections->InsertCoincident(
                     coincident->end_t_, coincident->coin_end_.PerpT(), coincident->PointLast()) <
                 0) &&
                index >= 0) {
                intersections->ClearCoincidence(index);
            }
        } while ((coincident = coincident->next_));
    }
    int zeroOneSet = EndsEqual(sect1, sect2, intersections);

    /*
     * if the final iteration contains an end (0 or 1),
     */
    if (sect1->removed_start_t_ && !(zeroOneSet & ZERO_S1_SET)) {
        /*
         * intersect perpendicular with opposite curve
         */
        TCoincident perp;
        perp.SetPerp(sect1->curve_, 0, sect1->curve_[0], sect2->curve_);
        if (perp.IsMatch()) {
            intersections->Insert(0, perp.PerpT(), perp.PerpPt());
        }
    }
    if (sect1->removed_end_t_ && !(zeroOneSet & ONE_S1_SET)) {
        TCoincident perp;
        perp.SetPerp(sect1->curve_, 1, sect1->PointLast(), sect2->curve_);
        if (perp.IsMatch()) {
            intersections->Insert(1, perp.PerpT(), perp.PerpPt());
        }
    }
    if (sect2->removed_start_t_ && !(zeroOneSet & ZERO_S2_SET)) {
        TCoincident perp;
        perp.SetPerp(sect2->curve_, 0, sect2->curve_[0], sect1->curve_);
        if (perp.IsMatch()) {
            intersections->Insert(perp.PerpT(), 0, perp.PerpPt());
        }
    }
    if (sect2->removed_end_t_ && !(zeroOneSet & ONE_S2_SET)) {
        TCoincident perp;
        perp.SetPerp(sect2->curve_, 1, sect2->PointLast(), sect1->curve_);
        if (perp.IsMatch()) {
            intersections->Insert(perp.PerpT(), 1, perp.PerpPt());
        }
    }

    /*
     * }
     */
    if (!sect1->head_ || !sect2->head_) {
        return;
    }
    sect1->RecoverCheckCollapse();
    sect2->RecoverCheckCollapse();
    TSpan* result1 = sect1->head_;

    /*
     * check heads and tails for zero and ones and insert them if we haven't already done so
     */
    const TSpan* head1 = result1;
    if (!(zeroOneSet & ZERO_S1_SET) && ApproximatelyLessThanZero(head1->start_t_)) {
        const DoublePoint& start1 = sect1->curve_[0];
        if (head1->IsBounded()) {
            double t = head1->ClosestBoundedT(start1);
            if (sect2->curve_.PtAtT(t).ApproximatelyEqual(start1)) {
                intersections->Insert(0, t, start1);
            }
        }
    }
    const TSpan* head2 = sect2->head_;
    if (!(zeroOneSet & ZERO_S2_SET) && ApproximatelyLessThanZero(head2->start_t_)) {
        const DoublePoint& start2 = sect2->curve_[0];
        if (head2->IsBounded()) {
            double t = head2->ClosestBoundedT(start2);
            if (sect1->curve_.PtAtT(t).ApproximatelyEqual(start2)) {
                intersections->Insert(t, 0, start2);
            }
        }
    }
    if (!(zeroOneSet & ONE_S1_SET)) {
        const TSpan* tail1 = sect1->Tail();
        if (!tail1) {
            return;
        }
        if (ApproximatelyGreaterThanOne(tail1->end_t_)) {
            const DoublePoint& end1 = sect1->PointLast();
            if (tail1->IsBounded()) {
                double t = tail1->ClosestBoundedT(end1);
                if (sect2->curve_.PtAtT(t).ApproximatelyEqual(end1)) {
                    intersections->Insert(1, t, end1);
                }
            }
        }
    }
    if (!(zeroOneSet & ONE_S2_SET)) {
        const TSpan* tail2 = sect2->Tail();
        if (!tail2) {
            return;
        }
        if (ApproximatelyGreaterThanOne(tail2->end_t_)) {
            const DoublePoint& end2 = sect2->PointLast();
            if (tail2->IsBounded()) {
                double t = tail2->ClosestBoundedT(end2);
                if (sect1->curve_.PtAtT(t).ApproximatelyEqual(end2)) {
                    intersections->Insert(t, 1, end2);
                }
            }
        }
    }
    ClosestSect closest;
    do {
        while (result1 && result1->coin_start_.IsMatch() && result1->coin_end_.IsMatch()) {
            result1 = result1->next_;
        }
        if (!result1) {
            break;
        }
        TSpan* result2 = sect2->head_;
        while (result2) {
            closest.Find(result1, result2);
            result2 = result2->next_;
        }
    } while ((result1 = result1->next_));
    closest.Finish(intersections);

    /*
     * if there is more than one intersection and it isn't already coincident, check
     */
    int last = intersections->Used() - 1;
    for (int index = 0; index < last;) {
        if (intersections->IsCoincident(index) && intersections->IsCoincident(index + 1)) {
            ++index;
            continue;
        }
        double      midT  = ((*intersections)[0][index] + (*intersections)[0][index + 1]) / 2;
        DoublePoint midPt = sect1->curve_.PtAtT(midT);

        /*
         * intersect perpendicular with opposite curve
         */
        TCoincident perp;
        perp.SetPerp(sect1->curve_, midT, midPt, sect2->curve_);
        if (!perp.IsMatch()) {
            ++index;
            continue;
        }
        if (intersections->IsCoincident(index)) {
            intersections->RemoveOne(index);
            --last;
        } else if (intersections->IsCoincident(index + 1)) {
            intersections->RemoveOne(index + 1);
            --last;
        } else {
            intersections->SetCoincident(index++);
        }
        intersections->SetCoincident(index);
    }
}

/**
 * @brief Compute the common geometry of the supplied operands.
 * @param q1 First quadratic in the pair.
 * @param q2 Second quadratic in the pair.
 * @return Number of accepted contacts.
 */
int Intersections::Intersect(const DQuad& q1, const DQuad& q2) {
    TQuad quad1(q1);
    TQuad quad2(q2);
    TSect sect1(quad1);
    TSect sect2(quad2);
    TSect::BinarySearch(&sect1, &sect2, this);
    return Used();
}

/**
 * @brief Compute the common geometry of the supplied operands.
 * @param c First scalar operand.
 * @param q Control geometry in path coordinates.
 * @return Number of accepted contacts.
 */
int Intersections::Intersect(const DConic& c, const DQuad& q) {
    TConic conic(c);
    TQuad  quad(q);
    TSect  sect1(conic);
    TSect  sect2(quad);
    TSect::BinarySearch(&sect1, &sect2, this);
    return Used();
}

/**
 * @brief Compute the common geometry of the supplied operands.
 * @param c1 First curve in the contact pair.
 * @param c2 Second curve in the contact pair.
 * @return Number of accepted contacts.
 */
int Intersections::Intersect(const DConic& c1, const DConic& c2) {
    TConic conic1(c1);
    TConic conic2(c2);
    TSect  sect1(conic1);
    TSect  sect2(conic2);
    TSect::BinarySearch(&sect1, &sect2, this);
    return Used();
}

/**
 * @brief Compute the common geometry of the supplied operands.
 * @param c Control geometry in path coordinates.
 * @param q Control geometry in path coordinates.
 * @return Number of accepted contacts.
 */
int Intersections::Intersect(const DCubic& c, const DQuad& q) {
    TCubic cubic(c);
    TQuad  quad(q);
    TSect  sect1(cubic);
    TSect  sect2(quad);
    TSect::BinarySearch(&sect1, &sect2, this);
    return Used();
}

/**
 * @brief Compute the common geometry of the supplied operands.
 * @param cu Control geometry in path coordinates.
 * @param co Second scalar operand.
 * @return Number of accepted contacts.
 */
int Intersections::Intersect(const DCubic& cu, const DConic& co) {
    TCubic cubic(cu);
    TConic conic(co);
    TSect  sect1(cubic);
    TSect  sect2(conic);
    TSect::BinarySearch(&sect1, &sect2, this);
    return Used();
}

/**
 * @brief Compute the common geometry of the supplied operands.
 * @param c1 First curve in the contact pair.
 * @param c2 Second curve in the contact pair.
 * @return Number of accepted contacts.
 */
int Intersections::Intersect(const DCubic& c1, const DCubic& c2) {
    TCubic cubic1(c1);
    TCubic cubic2(c2);
    TSect  sect1(cubic1);
    TSect  sect2(cubic2);
    TSect::BinarySearch(&sect1, &sect2, this);
    return Used();
}

}
