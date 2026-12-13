/**
 * @file angle.cc
 * @brief Cyclic ordering of outgoing directions at contour junctions.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "angle.h"
#include "../curve/cubic.h"
#include "../curve/curve.h"
#include "../curve/line.h"
#include "../curve/point.h"
#include "../intersection/intersections.h"
#include "../storage.h"
#include "segment.h"
#include "span.h"

namespace XOS::Picasso::Detail::Boolean {

/*
 * Angles are sorted counterclockwise. The smallest angle has a positive x and the smallest
 *    positive y. The largest angle has a positive x and a zero y.
 */

/*
 * quarter angle values for sector
 *
 * 31   x > 0, y == 0              horizontal line (to the right)
 * 0    x > 0, y == epsilon        quad/cubic horizontal tangent eventually going +y
 * 1    x > 0, y > 0, x > y        nearer horizontal angle
 * 2                  x + e == y   quad/cubic 45 going horiz
 * 3    x > 0, y > 0, x == y       45 angle
 * 4                  x == y + e   quad/cubic 45 going vert
 * 5    x > 0, y > 0, x < y        nearer vertical angle
 * 6    x == epsilon, y > 0        quad/cubic vertical tangent eventually going +x
 * 7    x == 0, y > 0              vertical line (to the top)
 *
 *                                       8  7  6
 *                                  9       |       5
 *                               10         |          4
 *                             11           |            3
 *                           12  \          |           / 2
 *                          13              |              1
 *                         14               |               0
 *                         15 --------------+------------- 31
 *                         16               |              30
 *                          17              |             29
 *                           18  /          |          \ 28
 *                             19           |           27
 *                               20         |         26
 *                                  21      |      25
 *                                      22 23 24
 */

/**
 * @brief Determine whether this direction belongs between the candidate and its successor.
 * @param test Candidate to compare with the current geometry.
 * @return True when the candidate can precede this direction in cyclic order.
 */
bool GraphAngle::After(GraphAngle* test) {
    GraphAngle* lh = test;
    GraphAngle* rh = lh->next_;

    part_.curve_ = original_curve_part_;

    /*
     * Adjust lh and rh to share the same origin (floating point error in intersections can mean
     * they aren't exactly the same).
     */
    lh->part_.curve_    = lh->original_curve_part_;
    lh->part_.curve_[0] = part_.curve_[0];
    rh->part_.curve_    = rh->original_curve_part_;
    rh->part_.curve_[0] = part_.curve_[0];
    if (lh->compute_sector_ && !lh->ComputeSector()) {
        return true;
    }
    if (compute_sector_ && !this->ComputeSector()) {
        return true;
    }
    if (rh->compute_sector_ && !rh->ComputeSector()) {
        return true;
    }
    bool ltrOverlap = (lh->sector_mask_ | rh->sector_mask_) & sector_mask_;
    bool lrOverlap  = lh->sector_mask_ & rh->sector_mask_;

    /*
     * set to -1 if either order works
     */
    int lrOrder;

    /*
     * no lh/rh sector overlap
     */
    if (!lrOverlap) {
        /*
         * no lh/this/rh sector overlap
         */
        if (!ltrOverlap) {
            return (lh->sector_end_ > rh->sector_start_) ^ (sector_start_ > lh->sector_end_) ^
                   (sector_start_ > rh->sector_start_);
        }
        int lrGap = (rh->sector_start_ - lh->sector_start_ + 32) & 0x1f;

        /*
         * A tiny change can move the start +/- 4. The order can only be determined if
         *            lr gap is not 12 to 20 or -12 to -20.
         *                -31 ..-21      1
         *                -20 ..-12     -1
         *                -11 .. -1      0
         *                  0          shouldn't get here
         *                 11 ..  1      1
         *                 12 .. 20     -1
         *                 21 .. 31      0
         */
        lrOrder = lrGap > 20 ? 0 : lrGap > 11 ? -1 : 1;
    } else {
        lrOrder = lh->Orderable(rh);
        if (!ltrOverlap && lrOrder >= 0) {
            return !lrOrder;
        }
    }
    int ltOrder;

    if (lh->sector_mask_ & sector_mask_) {
        ltOrder = lh->Orderable(this);
    } else {
        int ltGap = (sector_start_ - lh->sector_start_ + 32) & 0x1f;
        ltOrder   = ltGap > 20 ? 0 : ltGap > 11 ? -1 : 1;
    }
    int trOrder;
    if (rh->sector_mask_ & sector_mask_) {
        trOrder = this->Orderable(rh);
    } else {
        int trGap = (rh->sector_start_ - sector_start_ + 32) & 0x1f;
        trOrder   = trGap > 20 ? 0 : trGap > 11 ? -1 : 1;
    }
    this->AlignmentSameSide(lh, &ltOrder);
    this->AlignmentSameSide(rh, &trOrder);
    if (lrOrder >= 0 && ltOrder >= 0 && trOrder >= 0) {
        return lrOrder ? (ltOrder & trOrder) : (ltOrder | trOrder);
    }

    /*
     * There's not enough information to sort. Get the pairs of angles in opposite planes.
     * If an order is < 0, the pair is already in an opposite plane. Check the remaining pairs.
     * FIXME : once all variants are understood, rewrite this more simply
     */
    if (ltOrder == 0 && lrOrder == 0) {
        /*
         * FIXME : once this is verified to work, remove one opposite angle call
         */

        bool ltOpposite = lh->OppositePlanes(this);

        return ltOpposite;
    } else if (ltOrder == 1 && trOrder == 0) {
        bool trOpposite = OppositePlanes(rh);
        return trOpposite;
    } else if (lrOrder == 1 && trOrder == 1) {
        bool lrOpposite = lh->OppositePlanes(rh);
        return lrOpposite;
    }

    /*
     * If a pair couldn't be ordered, there's not enough information to determine the sort.
     * Refer to:  https://docs.google.com/drawings/d/1KV-8SJTedku9fj4K6fd1SB-8divuV_uivHVsSgwXICQ
     */
    if (unorderable_ || lh->unorderable_ || rh->unorderable_) {
        /*
         * limit to lines; should work with curves, but wait for a failing test to verify
         */
        if (!part_.IsCurve() && !lh->part_.IsCurve() && !rh->part_.IsCurve()) {
            /*
             * see if original raw data is orderable
             * if two share a point, check if third has both points in same half plane
             */
            int ltShare = lh->original_curve_part_[0] == original_curve_part_[0];
            int lrShare = lh->original_curve_part_[0] == rh->original_curve_part_[0];
            int trShare = original_curve_part_[0] == rh->original_curve_part_[0];

            /*
             * if only one pair are the same, the third point touches neither of the pair
             */
            if (ltShare + lrShare + trShare == 1) {
                if (lrShare) {
                    int ltOOrder = lh->LinesOnOriginalSide(this);
                    int rtOOrder = rh->LinesOnOriginalSide(this);
                    if ((rtOOrder ^ ltOOrder) == 1) {
                        return ltOOrder;
                    }
                } else if (trShare) {
                    int tlOOrder = this->LinesOnOriginalSide(lh);
                    int rlOOrder = rh->LinesOnOriginalSide(lh);
                    if ((tlOOrder ^ rlOOrder) == 1) {
                        return rlOOrder;
                    }
                } else {
                    int trOOrder = rh->LinesOnOriginalSide(this);
                    int lrOOrder = lh->LinesOnOriginalSide(rh);

                    /*
                     * result must be 0 and 1 or 1 and 0 to be valid
                     */
                    if ((lrOOrder ^ trOOrder) == 1) {
                        return trOOrder;
                    }
                }
            }
        }
    }
    if (lrOrder < 0) {
        if (ltOrder < 0) {
            return trOrder;
        }
        return ltOrder;
    }
    return !lrOrder;
}

/**
 * @brief Determine which side of the directed line contains the controls.
 * @param origin Reference point for the orientation calculation.
 * @param line Directed line used for projection or intersection.
 * @param test Candidate to compare with the current geometry.
 * @param useOriginal Whether to compare the controls before endpoint alignment.
 * @return Sign of the common side, or zero for an inconclusive test.
 */
int GraphAngle::LineOnOneSide(
    const DoublePoint&  origin,
    const DoubleVector& line,
    const GraphAngle*   test,
    bool                useOriginal) const {
    double            crosses[3];
    ContourPath::Verb testVerb  = test->Segment()->Verb();
    int               iMax      = GraphVerbToPoints(testVerb);
    const DCurve&     testCurve = useOriginal ? test->original_curve_part_ : test->part_.curve_;
    for (int index = 1; index <= iMax; ++index) {
        double xy1         = line.x_ * (testCurve[index].y_ - origin.y_);
        double xy2         = line.y_ * (testCurve[index].x_ - origin.x_);
        crosses[index - 1] = AlmostBequalUlps(xy1, xy2) ? 0 : xy1 - xy2;
    }
    if (crosses[0] * crosses[1] < 0) {
        return -1;
    }
    if (ContourPath::CUBIC_VERB == testVerb) {
        if (crosses[0] * crosses[2] < 0 || crosses[1] * crosses[2] < 0) {
            return -1;
        }
    }
    if (crosses[0]) {
        return crosses[0] < 0;
    }
    if (crosses[1]) {
        return crosses[1] < 0;
    }
    if (ContourPath::CUBIC_VERB == testVerb && crosses[2]) {
        return crosses[2] < 0;
    }
    return -2;
}

/*
 * given a line, see if the opposite curve's convex hull is all on one side
 * returns -1=not on one side    0=this CW of test   1=this CCW of test
 */

/**
 * @brief Determine which side of the directed line contains the controls.
 * @param test Candidate to compare with the current geometry.
 * @param useOriginal Whether to compare the controls before endpoint alignment.
 * @return Sign of the common side, or zero for an inconclusive test.
 */
int GraphAngle::LineOnOneSide(const GraphAngle* test, bool useOriginal) {
    DoublePoint  origin = part_.curve_[0];
    DoubleVector line   = part_.curve_[1] - origin;
    int          result = this->LineOnOneSide(origin, line, test, useOriginal);
    if (-2 == result) {
        unorderable_ = true;
        result       = -1;
    }
    return result;
}

/*
 * experiment works only with lines for now
 */

/**
 * @brief Verify the relative side before translating the origins.
 * @param test Candidate to compare with the current geometry.
 * @return Relative side before endpoint alignment.
 */
int GraphAngle::LinesOnOriginalSide(const GraphAngle* test) {
    DoublePoint   origin = original_curve_part_[0];
    DoubleVector  line   = original_curve_part_[1] - origin;
    double        dots[2];
    double        crosses[2];
    const DCurve& testCurve = test->original_curve_part_;
    for (int index = 0; index < 2; ++index) {
        DoubleVector testLine = testCurve[index] - origin;
        double       xy1      = line.x_ * testLine.y_;
        double       xy2      = line.y_ * testLine.x_;
        dots[index]           = line.x_ * testLine.x_ + line.y_ * testLine.y_;
        crosses[index]        = AlmostBequalUlps(xy1, xy2) ? 0 : xy1 - xy2;
    }
    if (crosses[0] * crosses[1] < 0) {
        return -1;
    }
    if (crosses[0]) {
        return crosses[0] < 0;
    }
    if (crosses[1]) {
        return crosses[1] < 0;
    }
    if ((!dots[0] && dots[1] < 0) || (dots[0] < 0 && !dots[1])) {
        /*
         * 180 degrees apart
         */
        return 2;
    }
    unorderable_ = true;
    return -1;
}

/*
 * To sort the angles, all curves are translated to have the same starting point.
 * If the curve's control point in its original position is on one side of a compared line,
 * and translated is on the opposite side, reverse the previously computed order.
 */

/**
 * @brief Correct the angular comparison after translating both origins.
 * @param test Candidate to compare with the current geometry.
 * @param order Relative angular order of the two candidates.
 */
void GraphAngle::AlignmentSameSide(const GraphAngle* test, int* order) const {
    if (*order < 0) {
        return;
    }
    if (part_.IsCurve()) {
        /*
         * This should support all curve types, but only bug that requires this has lines
         * Turning on for curves causes existing tests to fail
         */
        return;
    }
    if (test->part_.IsCurve()) {
        return;
    }
    const DoublePoint& xOrigin = test->part_.curve_.line_[0];
    const DoublePoint& oOrigin = test->original_curve_part_.line_[0];
    if (xOrigin == oOrigin) {
        return;
    }
    int          iMax  = GraphVerbToPoints(this->Segment()->Verb());
    DoubleVector xLine = test->part_.curve_.line_[1] - xOrigin;
    DoubleVector oLine = test->original_curve_part_.line_[1] - oOrigin;
    for (int index = 1; index <= iMax; ++index) {
        const DoublePoint& testPt = part_.curve_[index];
        double             xCross = oLine.CrossCheck(testPt - xOrigin);
        double             oCross = xLine.CrossCheck(testPt - oOrigin);
        if (oCross * xCross < 0) {
            *order ^= 1;
            break;
        }
    }
}

/**
 * @brief Test whether the angular sweep crosses the positive horizontal ray.
 * @return True when the sector range wraps past the positive horizontal axis.
 */
bool GraphAngle::CheckCrossesZero() const {
    int  start       = std::min(sector_start_, sector_end_);
    int  end         = std::max(sector_start_, sector_end_);
    bool crossesZero = end - start > 16;
    return crossesZero;
}

/**
 * @brief Distinguish nearly parallel directions at the junction.
 * @param rh Right operand of the comparison.
 * @return True when the directions are effectively parallel.
 */
bool GraphAngle::CheckParallel(GraphAngle* rh) {
    DoubleVector        scratch[2];
    const DoubleVector *sweep, *tweep;
    if (this->part_.IsOrdered()) {
        sweep = this->part_.sweep_;
    } else {
        scratch[0] = this->part_.curve_[1] - this->part_.curve_[0];
        sweep      = &scratch[0];
    }
    if (rh->part_.IsOrdered()) {
        tweep = rh->part_.sweep_;
    } else {
        scratch[1] = rh->part_.curve_[1] - rh->part_.curve_[0];
        tweep      = &scratch[1];
    }
    double s0xt0 = sweep->CrossCheck(*tweep);
    if (TangentsDiverge(rh, s0xt0)) {
        return s0xt0 < 0;
    }

    /*
     * compute the perpendicular to the endpoints and see where it intersects the opposite curve
     * if the intersections within the t range, do a cross check on those
     */
    bool inside;
    if (!end_->Contains(rh->end_)) {
        if (this->EndToSide(rh, &inside)) {
            return inside;
        }
        if (rh->EndToSide(this, &inside)) {
            return !inside;
        }
    }
    if (this->MidToSide(rh, &inside)) {
        return inside;
    }
    if (rh->MidToSide(this, &inside)) {
        return !inside;
    }

    /*
     * compute the cross check from the mid T values (last resort)
     */
    DoubleVector m0    = Segment()->DPtAtT(this->MidT()) - this->part_.curve_[0];
    DoubleVector m1    = rh->Segment()->DPtAtT(rh->MidT()) - rh->part_.curve_[0];
    double       m0xm1 = m0.CrossCheck(m1);
    if (m0xm1 == 0) {
        this->unorderable_ = true;
        rh->unorderable_   = true;
        return true;
    }
    return m0xm1 < 0;
}

/*
 * the original angle is too short to get meaningful sector information
 * lengthen it until it is long enough to be meaningful or leave it unset if lengthening it
 * would cause it to intersect one of the adjacent angles
 */

/**
 * @brief Classify the direction by the angular extent of its control hull.
 * @return True when the angle could be placed in the cyclic order.
 */
bool GraphAngle::ComputeSector() {
    if (computed_sector_) {
        return !unorderable_;
    }
    computed_sector_        = true;
    bool           stepUp   = start_->T() < end_->T();
    GraphSpanBase* checkEnd = end_;
    if (checkEnd->Final() && stepUp) {
        unorderable_ = true;
        return false;
    }
    do {
        /*
         * advance end
         */
        const GraphSegment*  other = checkEnd->Segment();
        const GraphSpanBase* oSpan = other->Head();
        do {
            if (oSpan->Segment() != Segment()) {
                continue;
            }
            if (oSpan == checkEnd) {
                continue;
            }
            if (!ApproximatelyEqual(oSpan->T(), checkEnd->T())) {
                continue;
            }
            goto recomputeSector;
        } while (!oSpan->Final() && (oSpan = oSpan->UpCast()->Next()));
        checkEnd =
            stepUp ? !checkEnd->Final() ? checkEnd->UpCast()->Next() : nullptr : checkEnd->Prev();
    } while (checkEnd);
recomputeSector:
    GraphSpanBase* computedEnd = stepUp     ? checkEnd ? checkEnd->Prev() : end_->Segment()->Head()
                                     : checkEnd ? checkEnd->UpCast()->Next()
                                            : end_->Segment()->Tail();
    if (checkEnd == end_ || computedEnd == end_ || computedEnd == start_) {
        unorderable_ = true;
        return false;
    }
    if (stepUp != (start_->T() < computedEnd->T())) {
        unorderable_ = true;
        return false;
    }
    GraphSpanBase* saveEnd = end_;
    computed_end_ = end_ = computedEnd;
    SetSpans();
    SetSector();
    end_ = saveEnd;
    return !unorderable_;
}

/**
 * @brief Compare the angular ranges of the two control polygons.
 * @param rh Right operand of the comparison.
 * @return Relative orientation or an ambiguous ordering.
 */
int GraphAngle::ConvexHullOverlaps(const GraphAngle* rh) {
    const DoubleVector* sweep     = this->part_.sweep_;
    const DoubleVector* tweep     = rh->part_.sweep_;
    double              s0xs1     = sweep[0].CrossCheck(sweep[1]);
    double              s0xt0     = sweep[0].CrossCheck(tweep[0]);
    double              s1xt0     = sweep[1].CrossCheck(tweep[0]);
    bool                tBetweenS = s0xs1 > 0 ? s0xt0 > 0 && s1xt0 < 0 : s0xt0 < 0 && s1xt0 > 0;
    double              s0xt1     = sweep[0].CrossCheck(tweep[1]);
    double              s1xt1     = sweep[1].CrossCheck(tweep[1]);
    tBetweenS |= s0xs1 > 0 ? s0xt1 > 0 && s1xt1 < 0 : s0xt1 < 0 && s1xt1 > 0;
    double t0xt1 = tweep[0].CrossCheck(tweep[1]);
    if (tBetweenS) {
        return -1;
    }

    /*
     * s0 to s1 equals t0 to t1
     */
    if ((s0xt0 == 0 && s1xt1 == 0) || (s1xt0 == 0 && s0xt1 == 0)) {
        return -1;
    }
    bool sBetweenT = t0xt1 > 0 ? s0xt0 < 0 && s0xt1 > 0 : s0xt0 > 0 && s0xt1 < 0;
    sBetweenT |= t0xt1 > 0 ? s1xt0 < 0 && s1xt1 > 0 : s1xt0 > 0 && s1xt1 < 0;
    if (sBetweenT) {
        return -1;
    }

    /*
     * if all of the sweeps are in the same half plane, then the order of any pair is enough
     */
    if (s0xt0 >= 0 && s0xt1 >= 0 && s1xt0 >= 0 && s1xt1 >= 0) {
        return 0;
    }
    if (s0xt0 <= 0 && s0xt1 <= 0 && s1xt0 <= 0 && s1xt1 <= 0) {
        return 1;
    }

    /*
     * if the outside sweeps are greater than 180 degress:
     * first assume the inital tangents are the ordering
     * if the midpoint direction matches the inital order, that is enough
     */
    DoubleVector m0    = this->Segment()->DPtAtT(this->MidT()) - this->part_.curve_[0];
    DoubleVector m1    = rh->Segment()->DPtAtT(rh->MidT()) - rh->part_.curve_[0];
    double       m0xm1 = m0.CrossCheck(m1);
    if (s0xt0 > 0 && m0xm1 > 0) {
        return 0;
    }
    if (s0xt0 < 0 && m0xm1 < 0) {
        return 1;
    }
    if (TangentsDiverge(rh, s0xt0)) {
        return s0xt0 < 0;
    }
    return m0xm1 < 0;
}

/*
 * OPTIMIZATION: longest can all be either lazily computed here or precomputed in setup
 */

/**
 * @brief Compare the full control extent with the trial separation.
 * @param dist Trial separation in path units.
 * @return Longest distance between controls divided by the supplied separation.
 */
double GraphAngle::DistEndRatio(double dist) const {
    double              longest = 0;
    const GraphSegment& segment = *this->Segment();
    int                 ptCount = GraphVerbToPoints(segment.Verb());
    const FloatPoint*   pts     = segment.Pts();
    for (int idx1 = 0; idx1 <= ptCount - 1; ++idx1) {
        for (int idx2 = idx1 + 1; idx2 <= ptCount; ++idx2) {
            if (idx1 == idx2) {
                continue;
            }
            DoubleVector v;
            v.Set(pts[idx2] - pts[idx1]);
            double lenSq = v.LengthSquared();
            longest      = std::max(longest, lenSq);
        }
    }
    return sqrt(longest) / dist;
}

/**
 * @brief Check whether the terminal portions meet before their endpoints.
 * @param rh Right operand of the comparison.
 * @return True when the two terminal sections meet.
 */
bool GraphAngle::EndsIntersect(GraphAngle* rh) {
    ContourPath::Verb lVerb  = this->Segment()->Verb();
    ContourPath::Verb rVerb  = rh->Segment()->Verb();
    int               lPts   = GraphVerbToPoints(lVerb);
    int               rPts   = GraphVerbToPoints(rVerb);
    DLine             rays[] = {
        {{this->part_.curve_[0], rh->part_.curve_[rPts]}},
        {{this->part_.curve_[0], this->part_.curve_[lPts]}}};
    if (this->end_->Contains(rh->end_)) {
        return CheckParallel(rh);
    }
    double smallTs[2] = {-1, -1};
    bool   limited[2] = {false, false};
    for (int index = 0; index < 2; ++index) {
        ContourPath::Verb cVerb = index ? rVerb : lVerb;

        /*
         * if the curve is a line, then the line and the ray intersect only at their crossing
         */
        if (cVerb == ContourPath::LINE_VERB) {
            continue;
        }
        const GraphSegment& segment = index ? *rh->Segment() : *this->Segment();
        Intersections       i;
        (*kCurveIntersectRay[cVerb])(segment.Pts(), segment.Weight(), rays[index], &i);
        double tStart      = index ? rh->start_->T() : this->start_->T();
        double tEnd        = index ? rh->computed_end_->T() : this->computed_end_->T();
        bool   testAscends = tStart < (index ? rh->computed_end_->T() : this->computed_end_->T());
        double t           = testAscends ? 0 : 1;
        for (int idx2 = 0; idx2 < i.Used(); ++idx2) {
            double testT = i[0][idx2];
            if (!ApproximatelyBetweenOrderable(tStart, testT, tEnd)) {
                continue;
            }
            if (ApproximatelyEqualOrderable(tStart, testT)) {
                continue;
            }
            smallTs[index] = t = testAscends ? std::max(t, testT) : std::min(t, testT);
            limited[index]     = ApproximatelyEqualOrderable(t, tEnd);
        }
    }
    bool         sRayLonger   = false;
    DoubleVector sCept        = {0, 0};
    double       sCeptT       = -1;
    int          sIndex       = -1;
    bool         useIntersect = false;
    for (int index = 0; index < 2; ++index) {
        if (smallTs[index] < 0) {
            continue;
        }
        const GraphSegment& segment = index ? *rh->Segment() : *this->Segment();
        const DoublePoint&  dPt     = segment.DPtAtT(smallTs[index]);
        DoubleVector        cept    = dPt - rays[index][0];

        /*
         * If this point is on the curve, it should have been detected earlier by ordinary
         * curve intersection. This may be hard to determine in general, but for lines,
         * the point could be close to or equal to its end, but shouldn't be near the start.
         */
        if ((index ? lPts : rPts) == 1) {
            DoubleVector total = rays[index][1] - rays[index][0];
            if (cept.LengthSquared() * 2 < total.LengthSquared()) {
                continue;
            }
        }
        DoubleVector end = rays[index][1] - rays[index][0];
        if (cept.x_ * end.x_ < 0 || cept.y_ * end.y_ < 0) {
            continue;
        }
        double rayDist   = cept.Length();
        double endDist   = end.Length();
        bool   rayLonger = rayDist > endDist;
        if (limited[0] && limited[1] && rayLonger) {
            useIntersect = true;
            sRayLonger   = rayLonger;
            sCept        = cept;
            sCeptT       = smallTs[index];
            sIndex       = index;
            break;
        }
        double delta = fabs(rayDist - endDist);
        double minX, minY, maxX, maxY;
        minX = minY = kScalarInfinity;
        maxX = maxY           = -kScalarInfinity;
        const DCurve& curve   = index ? rh->part_.curve_ : this->part_.curve_;
        int           ptCount = index ? rPts : lPts;
        for (int idx2 = 0; idx2 <= ptCount; ++idx2) {
            minX = std::min(minX, curve[idx2].x_);
            minY = std::min(minY, curve[idx2].y_);
            maxX = std::max(maxX, curve[idx2].x_);
            maxY = std::max(maxY, curve[idx2].y_);
        }
        double maxWidth = std::max(maxX - minX, maxY - minY);
        delta           = IeeeDivide(delta, maxWidth);

        /*
         * This fixes skbug.com/40039654
         * Larger changes (like changing the constant in the next block) cause other
         * tests to fail as documented in the bug.
         * This could probably become a more general test: e.g., if translating the
         * curve causes the cross product of any control point or end point to change
         * sign with regard to the opposite curve's hull, treat the curves as parallel.
         * Moreso, this points to the general fragility of this approach of assigning
         * winding by sorting the angles of curves sharing a common point, as mentioned
         * in the bug.
         */
        if (delta < 4e-3 && delta > 1e-3 && !useIntersect && part_.IsCurve() &&
            rh->part_.IsCurve() && original_curve_part_[0] != part_.curve_.line_[0]) {
            /*
             * see if original curve is on one side of hull; translated is on the other
             */
            const DoublePoint& origin       = rh->original_curve_part_[0];
            int                count        = GraphVerbToPoints(rh->Segment()->Verb());
            const DoubleVector line         = rh->original_curve_part_[count] - origin;
            int                originalSide = rh->LineOnOneSide(origin, line, this, true);
            if (originalSide >= 0) {
                int translatedSide = rh->LineOnOneSide(origin, line, this, false);
                if (originalSide != translatedSide) {
                    continue;
                }
            }
        }
        if (delta > 1e-3 && (useIntersect ^= true)) {
            sRayLonger = rayLonger;
            sCept      = cept;
            sCeptT     = smallTs[index];
            sIndex     = index;
        }
    }
    if (useIntersect) {
        const DCurve&       curve   = sIndex ? rh->part_.curve_ : this->part_.curve_;
        const GraphSegment& segment = sIndex ? *rh->Segment() : *this->Segment();
        double              tStart  = sIndex ? rh->start_->T() : start_->T();
        DoubleVector        mid     = segment.DPtAtT(tStart + (sCeptT - tStart) / 2) - curve[0];
        double              septDir = mid.CrossCheck(sCept);
        if (!septDir) {
            return CheckParallel(rh);
        }
        return sRayLonger ^ (sIndex == 0) ^ (septDir < 0);
    } else {
        return CheckParallel(rh);
    }
}

/**
 * @brief Use endpoint orientation to break a tangent tie.
 * @param rh Right operand of the comparison.
 * @param inside Receives the side classification when the comparison is conclusive.
 * @return True when the endpoint comparison resolves the order.
 */
bool GraphAngle::EndToSide(const GraphAngle* rh, bool* inside) const {
    const GraphSegment* segment = this->Segment();
    ContourPath::Verb   verb    = segment->Verb();
    DLine               rayEnd;
    rayEnd[0].Set(this->end_->Pt());
    rayEnd[1] = rayEnd[0];
    DoubleVector slopeAtEnd =
        (*kCurveDSlopeAtT[verb])(segment->Pts(), segment->Weight(), this->end_->T());
    rayEnd[1].x_ += slopeAtEnd.y_;
    rayEnd[1].y_ -= slopeAtEnd.x_;
    Intersections       iEnd;
    const GraphSegment* oppSegment = rh->Segment();
    ContourPath::Verb   oppVerb    = oppSegment->Verb();
    (*kCurveIntersectRay[oppVerb])(oppSegment->Pts(), oppSegment->Weight(), rayEnd, &iEnd);
    double endDist;
    int    closestEnd = iEnd.ClosestTo(rh->start_->T(), rh->end_->T(), rayEnd[0], &endDist);
    if (closestEnd < 0) {
        return false;
    }
    if (!endDist) {
        return false;
    }
    DoublePoint start;
    start.Set(this->start_->Pt());

    /*
     * OPTIMIZATION: multiple times in the code we find the max scalar
     */
    double minX, minY, maxX, maxY;
    minX = minY = kScalarInfinity;
    maxX = maxY          = -kScalarInfinity;
    const DCurve& curve  = rh->part_.curve_;
    int           oppPts = GraphVerbToPoints(oppVerb);
    for (int idx2 = 0; idx2 <= oppPts; ++idx2) {
        minX = std::min(minX, curve[idx2].x_);
        minY = std::min(minY, curve[idx2].y_);
        maxX = std::max(maxX, curve[idx2].x_);
        maxY = std::max(maxY, curve[idx2].y_);
    }
    double maxWidth = std::max(maxX - minX, maxY - minY);
    endDist         = IeeeDivide(endDist, maxWidth);

    /*
     * empirically found
     */
    if (!(endDist >= 5e-12)) {
        /*
         * ! above catches NaN
         */
        return false;
    }
    const DoublePoint* endPt  = &rayEnd[0];
    DoublePoint        oppPt  = iEnd.Pt(closestEnd);
    DoubleVector       vLeft  = *endPt - start;
    DoubleVector       vRight = oppPt - start;
    double             dir    = vLeft.CrossNoNormalCheck(vRight);
    if (!dir) {
        return false;
    }
    *inside = dir < 0;
    return true;
}

/*
 * y<0 y==0 y>0  x<0 x==0 x>0 xy<0 xy==0 xy>0
 *     0    x                      x               x
 *     1    x                      x          x
 *     2    x                      x    x
 *     3    x                  x        x
 *     4    x             x             x
 *     5    x             x                   x
 *     6    x             x                        x
 *     7         x        x                        x
 *     8             x    x                        x
 *     9             x    x                   x
 *     10            x    x             x
 *     11            x         x        x
 *     12            x             x    x
 *     13            x             x          x
 *     14            x             x               x
 *     15        x                 x               x
 */

/**
 * @brief Locate the sector.
 * @param verb Command selecting the curve degree and storage layout.
 * @param x Horizontal coordinate or scalar component.
 * @param y Vertical coordinate or scalar component.
 * @return Angular sector in thirty-seconds of a turn.
 */
int GraphAngle::FindSector(ContourPath::Verb verb, double x, double y) const {
    double absX = fabs(x);
    double absY = fabs(y);
    double xy   = ContourPath::LINE_VERB == verb || !AlmostEqualUlps(absX, absY) ? absX - absY : 0;

    /*
     * If there are four quadrants and eight octants, and since the Latin for sixteen is sedecim,
     * one could coin the term sedecimant for a space divided into 16 sections.
     * http://english.stackexchange.com/questions/133688/word-for-something-partitioned-into-16-parts
     */
    static const int sedecimant[3][3][3] = {

        /*
         * y<0           y==0           y>0
         * x<0 x==0 x>0  x<0 x==0 x>0  x<0 x==0 x>0
         */

        /*
         * abs(x) <  abs(y)
         */
        { {4, 3, 2},  {7, -1, 15}, {10, 11, 12}},

        /*
         * abs(x) == abs(y)
         */
        {{5, -1, 1}, {-1, -1, -1},  {9, -1, 13}},

        /*
         * abs(x) >  abs(y)
         */
        { {6, 3, 0},  {7, -1, 15},  {8, 11, 14}},
    };
    int sector = sedecimant[(xy >= 0) + (xy > 0)][(y >= 0) + (y > 0)][(x >= 0) + (x > 0)] * 2 + 1;
    return sector;
}

/**
 * @brief Read the shared state of this operation.
 * @return Borrowed shared state of this operation within this operation.
 */
GraphGlobalState* GraphAngle::GlobalState() const {
    return this->Segment()->GlobalState();
}

/**
 * @brief Place a candidate in geometric order and reconcile duplicate entries.
 * @param angle Incident direction at the junction.
 * @return True when the candidate could be integrated into the existing order.
 */
bool GraphAngle::Insert(GraphAngle* angle) {
    if (angle->next_) {
        if (LoopCount() >= angle->LoopCount()) {
            if (!Merge(angle)) {
                return true;
            }
        } else if (next_) {
            if (!angle->Merge(this)) {
                return true;
            }
        } else {
            angle->Insert(this);
        }
        return true;
    }
    bool singleton = nullptr == next_;
    if (singleton) {
        next_ = this;
    }
    GraphAngle* next = next_;
    if (next->next_ == this) {
        if (singleton || angle->After(this)) {
            this->next_  = angle;
            angle->next_ = next;
        } else {
            next->next_  = angle;
            angle->next_ = this;
        }
        return true;
    }
    GraphAngle* last          = this;
    bool        flipAmbiguity = false;
    do {
        if (angle->After(last) ^ (angle->TangentsAmbiguous() & flipAmbiguity)) {
            last->next_  = angle;
            angle->next_ = next;
            break;
        }
        last = next;
        if (last == this) {
            if (flipAmbiguity) {
                return false;
            }

            /*
             * We're in a loop. If a sort was ambiguous, flip it to end the loop.
             */
            flipAmbiguity = true;
        }
        next = next->next_;
    } while (true);
    return true;
}

/**
 * @brief Read the last interval assigned a winding count.
 * @return Borrowed last interval assigned a winding count within this operation.
 */
GraphSpanBase* GraphAngle::LastMarked() const {
    if (last_marked_) {
        if (last_marked_->Chased()) {
            return nullptr;
        }
        last_marked_->SetChased(true);
    }
    return last_marked_;
}

/**
 * @brief Search the circular incidence list for the requested entry.
 * @param angle Incident direction at the junction.
 * @return True when the incidence belongs to this circular chain.
 */
bool GraphAngle::LoopContains(const GraphAngle* angle) const {
    if (!next_) {
        return false;
    }
    const GraphAngle*   first    = this;
    const GraphAngle*   loop     = this;
    const GraphSegment* tSegment = angle->start_->Segment();
    double              tStart   = angle->start_->T();
    double              tEnd     = angle->end_->T();
    do {
        const GraphSegment* lSegment = loop->start_->Segment();
        if (lSegment != tSegment) {
            continue;
        }
        double lStart = loop->start_->T();
        if (lStart != tEnd) {
            continue;
        }
        double lEnd = loop->end_->T();
        if (lEnd == tStart) {
            return true;
        }
    } while ((loop = loop->next_) != first);
    return false;
}

/**
 * @brief Count all incidences encountered before returning to the starting edge.
 * @return Number of directed incidences in the circular list.
 */
int GraphAngle::LoopCount() const {
    int               count = 0;
    const GraphAngle* first = this;
    const GraphAngle* next  = this;
    do {
        next = next->next_;
        ++count;
    } while (next && next != first);
    return count;
}

/**
 * @brief Combine compatible entries while preserving their incident links.
 * @param angle Incident direction at the junction.
 * @return True when the entries can share a single chain.
 */
bool GraphAngle::Merge(GraphAngle* angle) {
    GraphAngle* working = angle;
    do {
        if (this == working) {
            return false;
        }
        working = working->next_;
    } while (working != angle);
    do {
        GraphAngle* next = working->next_;
        working->next_   = nullptr;
        Insert(working);
        working = next;
    } while (working != angle);

    /*
     * it's likely that a pair of the angles are unorderable
     */
    return true;
}

/**
 * @brief Read the midpoint of the parameter interval.
 * @return Midpoint of the parameter interval.
 */
double GraphAngle::MidT() const {
    return (start_->T() + end_->T()) / 2;
}

/**
 * @brief Probe the middle of the curve to distinguish nearly equal tangents.
 * @param rh Right operand of the comparison.
 * @param inside Receives the side classification when the comparison is conclusive.
 * @return True when the interior probe resolves the angular order.
 */
bool GraphAngle::MidToSide(const GraphAngle* rh, bool* inside) const {
    const GraphSegment* segment = this->Segment();
    ContourPath::Verb   verb    = segment->Verb();
    const FloatPoint&   startPt = this->start_->Pt();
    const FloatPoint&   endPt   = this->end_->Pt();
    DoublePoint         dStartPt;
    dStartPt.Set(startPt);
    DLine rayMid;
    rayMid[0].x_ = (startPt.x_ + endPt.x_) / 2;
    rayMid[0].y_ = (startPt.y_ + endPt.y_) / 2;
    rayMid[1].x_ = rayMid[0].x_ + (endPt.y_ - startPt.y_);
    rayMid[1].y_ = rayMid[0].y_ - (endPt.x_ - startPt.x_);
    Intersections iMid;
    (*kCurveIntersectRay[verb])(segment->Pts(), segment->Weight(), rayMid, &iMid);
    int iOutside = iMid.MostOutside(this->start_->T(), this->end_->T(), dStartPt);
    if (iOutside < 0) {
        return false;
    }
    const GraphSegment* oppSegment = rh->Segment();
    ContourPath::Verb   oppVerb    = oppSegment->Verb();
    Intersections       oppMid;
    (*kCurveIntersectRay[oppVerb])(oppSegment->Pts(), oppSegment->Weight(), rayMid, &oppMid);
    int oppOutside = oppMid.MostOutside(rh->start_->T(), rh->end_->T(), dStartPt);
    if (oppOutside < 0) {
        return false;
    }
    DoubleVector iSide   = iMid.Pt(iOutside) - dStartPt;
    DoubleVector oppSide = oppMid.Pt(oppOutside) - dStartPt;
    double       dir     = iSide.CrossCheck(oppSide);
    if (!dir) {
        return false;
    }
    *inside = dir < 0;
    return true;
}

/**
 * @brief Test whether the directions lie on opposite sides of the reference line.
 * @param rh Right operand of the comparison.
 * @return True when the directions occupy different half-planes.
 */
bool GraphAngle::OppositePlanes(const GraphAngle* rh) const {
    int startSpan = TAbs(rh->sector_start_ - sector_start_);
    return startSpan >= 8;
}

/**
 * @brief Read the angular order of the two directed edges.
 * @param rh Right operand of the comparison.
 * @return Zero for an earlier angle, one for a later angle, or minus one if ambiguous.
 */
int GraphAngle::Orderable(GraphAngle* rh) {
    int result;
    if (!part_.IsCurve()) {
        if (!rh->part_.IsCurve()) {
            double leftX  = tangent_half_.Dx();
            double leftY  = tangent_half_.Dy();
            double rightX = rh->tangent_half_.Dx();
            double rightY = rh->tangent_half_.Dy();
            double xRy    = leftX * rightY;
            double rxY    = rightX * leftY;
            if (xRy == rxY) {
                if (leftX * rightX < 0 || leftY * rightY < 0) {
                    /*
                     * exactly 180 degrees apart
                     */
                    return 1;
                }
                goto unorderable;
            }

            return xRy < rxY ? 1 : 0;
        }
        if ((result = this->LineOnOneSide(rh, false)) >= 0) {
            return result;
        }
        if (unorderable_ || ApproximatelyZero(rh->side_)) {
            goto unorderable;
        }
    } else if (!rh->part_.IsCurve()) {
        if ((result = rh->LineOnOneSide(this, false)) >= 0) {
            return result ? 0 : 1;
        }
        if (rh->unorderable_ || ApproximatelyZero(side_)) {
            goto unorderable;
        }
    } else if ((result = this->ConvexHullOverlaps(rh)) >= 0) {
        return result;
    }
    return this->EndsIntersect(rh) ? 1 : 0;
unorderable:
    unorderable_     = true;
    rh->unorderable_ = true;
    return -1;
}

/*
 * as is, this should be rarely called
 */

/**
 * @brief Read the previous link in traversal order.
 * @return Borrowed previous link in traversal order within this operation.
 */
GraphAngle* GraphAngle::Previous() const {
    GraphAngle* last = next_;
    do {
        GraphAngle* next = last->next_;
        if (next == this) {
            return last;
        }
        last = next;
    } while (true);
}

/**
 * @brief Read the source edge.
 * @return Borrowed source edge within this operation.
 */
GraphSegment* GraphAngle::Segment() const {
    return start_->Segment();
}

/**
 * @brief Replace the stored geometry with the supplied components.
 * @param start Incident vertex at the common origin.
 * @param end Endpoint determining the direction.
 */
void GraphAngle::Set(GraphSpanBase* start, GraphSpanBase* end) {
    start_        = start;
    computed_end_ = end_ = end;

    next_           = nullptr;
    compute_sector_ = computed_sector_ = check_coincidence_ = tangents_ambiguous_ = false;
    SetSpans();
    SetSector();
}

/**
 * @brief Record the spans.
 */
void GraphAngle::SetSpans() {
    unorderable_ = false;
    last_marked_ = nullptr;
    if (!start_) {
        unorderable_ = true;
        return;
    }
    const GraphSegment* segment = start_->Segment();
    const FloatPoint*   pts     = segment->Pts();

    /*
     * set at least the line part if not more
     */
    segment->SubDivide(start_, end_, &part_.curve_);
    original_curve_part_         = part_.curve_;
    const ContourPath::Verb verb = segment->Verb();
    part_.SetCurveHullSweep(verb);
    if (ContourPath::LINE_VERB != verb && !part_.IsCurve()) {
        DLine lineHalf;
        part_.curve_[1]         = part_.curve_[GraphVerbToPoints(verb)];
        original_curve_part_[1] = part_.curve_[1];
        lineHalf[0].Set(part_.curve_[0].AsFloatPoint());
        lineHalf[1].Set(part_.curve_[1].AsFloatPoint());
        tangent_half_.LineEndPoints(lineHalf);
        side_ = 0;
    }
    switch (verb) {
    case ContourPath::LINE_VERB: {
        const FloatPoint& cP1 = pts[start_->T() < end_->T()];
        DLine             lineHalf;
        lineHalf[0].Set(start_->Pt());
        lineHalf[1].Set(cP1);
        tangent_half_.LineEndPoints(lineHalf);
        side_ = 0;
    }
        return;
    case ContourPath::QUAD_VERB:
    case ContourPath::CONIC_VERB: {
        LineParameters tangentPart;
        (void)tangentPart.QuadEndPoints(part_.curve_.quad_);

        /*
         * not normalized -- compare sign only
         */
        side_ = -tangentPart.PointDistance(part_.curve_[2]);
    } break;
    case ContourPath::CUBIC_VERB: {
        LineParameters tangentPart;
        (void)tangentPart.CubicPart(part_.curve_.cubic_);
        side_ = -tangentPart.PointDistance(part_.curve_[3]);
        double testTs[4];

        /*
         * OPTIMIZATION: keep inflections precomputed with cubic segment?
         */
        int    testCount = DCubic::FindInflections(pts, testTs);
        double startT    = start_->T();
        double endT      = end_->T();
        double limitT    = endT;
        int    index;
        for (index = 0; index < testCount; ++index) {
            if (!Boolean::Between(startT, testTs[index], limitT)) {
                testTs[index] = -1;
            }
        }
        testTs[testCount++] = startT;
        testTs[testCount++] = endT;
        TQSort<double>(testTs, testTs + testCount);
        double bestSide  = 0;
        int    testCases = (testCount << 1) - 1;
        index            = 0;
        while (testTs[index] < 0) {
            ++index;
        }
        index <<= 1;
        for (; index < testCases; ++index) {
            int    testIndex = index >> 1;
            double testT     = testTs[testIndex];
            if (index & 1) {
                testT = (testT + testTs[testIndex + 1]) / 2;
            }
            DoublePoint    pt = DcubicXyAtT(pts, segment->Weight(), testT);
            LineParameters testPart;
            testPart.CubicEndPoints(part_.curve_.cubic_);
            double testSide = testPart.PointDistance(pt);
            if (fabs(bestSide) < fabs(testSide)) {
                bestSide = testSide;
            }
        }

        /*
         * compare sign only
         */
        side_ = -bestSide;
    } break;
    default: break;
    }
}

/**
 * @brief Record the sector.
 */
void GraphAngle::SetSector() {
    if (!start_) {
        unorderable_ = true;
        return;
    }
    const GraphSegment* segment = start_->Segment();
    ContourPath::Verb   verb    = segment->Verb();
    sector_start_               = this->FindSector(verb, part_.sweep_[0].x_, part_.sweep_[0].y_);
    if (sector_start_ < 0) {
        goto deferTilLater;
    }

    /*
     * if it's a line or line-like, note that both sectors are the same
     */
    if (!part_.IsCurve()) {
        sector_end_  = sector_start_;
        sector_mask_ = 1 << sector_start_;
        return;
    }

    sector_end_ = this->FindSector(verb, part_.sweep_[1].x_, part_.sweep_[1].y_);
    if (sector_end_ < 0) {
    deferTilLater:
        sector_start_ = sector_end_ = -1;
        sector_mask_                = 0;

        /*
         * can't determine sector until segment length can be found
         */
        compute_sector_ = true;
        return;
    }
    if (sector_end_ == sector_start_

        /*
         * if the sector has no span, it can't be an exact angle
         */
        && (sector_start_ & 3) != 3) {
        sector_mask_ = 1 << sector_start_;
        return;
    }
    bool crossesZero   = this->CheckCrossesZero();
    int  start         = std::min(sector_start_, sector_end_);
    bool curveBendsCCW = (sector_start_ == start) ^ crossesZero;

    /*
     * bump the start and end of the sector span if they are on exact compass points
     */
    if ((sector_start_ & 3) == 3) {
        sector_start_ = (sector_start_ + (curveBendsCCW ? 1 : 31)) & 0x1f;
    }
    if ((sector_end_ & 3) == 3) {
        sector_end_ = (sector_end_ + (curveBendsCCW ? 31 : 1)) & 0x1f;
    }
    crossesZero = this->CheckCrossesZero();
    start       = std::min(sector_start_, sector_end_);
    int end     = std::max(sector_start_, sector_end_);
    if (!crossesZero) {
        sector_mask_ = (unsigned)-1 >> (31 - end + start) << start;
    } else {
        sector_mask_ = (unsigned)-1 >> (31 - start) | ((unsigned)-1 << end);
    }
}

/**
 * @brief Select the lower-parameter span for a directed edge.
 * @return Borrowed graph span within the current operation.
 */
GraphSpan* GraphAngle::Starter() {
    return start_->Starter(end_);
}

/**
 * @brief Test whether the two tangent rays separate at the current scale.
 * @param rh Right operand of the comparison.
 * @param s0xt0 Signed cross product of the two starting directions.
 * @return True when the directions separate at the scale of the control hull.
 */
bool GraphAngle::TangentsDiverge(const GraphAngle* rh, double s0xt0) {
    if (s0xt0 == 0) {
        return false;
    }

    /*
     * if the ctrl tangents are not nearly parallel, use them
     * solve for opposite direction displacement scale factor == m
     * initial dir = v1.Cross(v2) == v2.x * v1.y - v2.y * v1.x
     * displacement of q1[1] : dq1 = { -m * v1.y, m * v1.x } + q1[1]
     * straight angle when : v2.x * (dq1.y - q1[0].y) == v2.y * (dq1.x - q1[0].x)
     * v2.x * (m * v1.x + v1.y) == v2.y * (-m * v1.y + v1.x)
     * - m * (v2.x * v1.x + v2.y * v1.y) == v2.x * v1.y - v2.y * v1.x
     * m = (v2.y * v1.x - v2.x * v1.y) / (v2.x * v1.x + v2.y * v1.y)
     * m = v1.Cross(v2) / v1.Dot(v2)
     */
    const DoubleVector* sweep = part_.sweep_;
    const DoubleVector* tweep = rh->part_.sweep_;
    double              s0dt0 = sweep[0].Dot(tweep[0]);
    if (!s0dt0) {
        return true;
    }

    double m            = s0xt0 / s0dt0;
    double sDist        = sweep[0].Length() * m;
    double tDist        = tweep[0].Length() * m;
    bool   useS         = fabs(sDist) < fabs(tDist);
    double mFactor      = fabs(useS ? this->DistEndRatio(sDist) : rh->DistEndRatio(tDist));
    tangents_ambiguous_ = mFactor >= 50 && mFactor < 200;

    /*
     * empirically found limit
     */
    return mFactor < 50;
}

}
