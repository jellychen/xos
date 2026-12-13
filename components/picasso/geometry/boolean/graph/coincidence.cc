/**
 * @file coincidence.cc
 * @brief Discovery, reconciliation and winding of coincident edge intervals.
 */

/*
 * Copyright 2015 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "coincidence.h"
#include "../curve/curve.h"
#include "../curve/line.h"
#include "../curve/point.h"
#include "../intersection/intersections.h"
#include "../storage.h"
#include "segment.h"

namespace XOS::Picasso::Detail::Boolean {

/*
 * returns true if coincident span's start and end are the same
 */

/**
 * @brief Detect a fragment whose controls have coalesced.
 * @param test Candidate to compare with the current geometry.
 * @return True when the fragment has no remaining geometric extent.
 */
bool CoincidentSpans::CheckCollapse(const GraphPtT* test) const {
    return (coin_pt_t_start_ == test && coin_pt_t_end_->Contains(test)) ||
           (coin_pt_t_end_ == test && coin_pt_t_start_->Contains(test)) ||
           (opp_pt_t_start_ == test && opp_pt_t_end_->Contains(test)) ||
           (opp_pt_t_end_ == test && opp_pt_t_start_->Contains(test));
}

/*
 * out of line since this function is referenced by address
 */

/**
 * @brief Access the terminal vertex on the primary overlap interval.
 * @return Borrowed graph point parameter within the current operation.
 */
const GraphPtT* CoincidentSpans::CoinPtTEnd() const {
    return coin_pt_t_end_;
}

/*
 * out of line since this function is referenced by address
 */

/**
 * @brief Access the initial vertex on the primary overlap interval.
 * @return Borrowed graph point parameter within the current operation.
 */
const GraphPtT* CoincidentSpans::CoinPtTStart() const {
    return coin_pt_t_start_;
}

/*
 * sets the span's end to the ptT referenced by the previous-next
 */

/**
 * @brief Align one end of a shared run with its matching vertex.
 * @param getEnd Whether to select the terminal endpoint.
 * @param setEnd Whether to adjust the terminal vertex.
 */
void CoincidentSpans::CorrectOneEnd(
    const GraphPtT* (CoincidentSpans::*getEnd)() const,
    void (CoincidentSpans::*setEnd)(const GraphPtT* ptT)) {
    const GraphPtT*      origPtT  = (this->*getEnd)();
    const GraphSpanBase* origSpan = origPtT->Span();
    const GraphSpan*     prev     = origSpan->Prev();
    const GraphPtT*      testPtT =
        prev ? prev->Next()->PtT() : origSpan->UpCast()->Next()->Prev()->PtT();
    if (origPtT != testPtT) {
        (this->*setEnd)(testPtT);
    }
}

/*
 * Please keep this in sync with debugCorrectEnds
 */

/*
 * an alternative approach.
 * makes all span ends agree with the segment's spans that define them
 */

/**
 * @brief Reconcile both endpoints after overlap splitting.
 */
void CoincidentSpans::CorrectEnds() {
    this->CorrectOneEnd(&CoincidentSpans::CoinPtTStart, &CoincidentSpans::SetCoinPtTStart);
    this->CorrectOneEnd(&CoincidentSpans::CoinPtTEnd, &CoincidentSpans::SetCoinPtTEnd);
    this->CorrectOneEnd(&CoincidentSpans::OppPtTStart, &CoincidentSpans::SetOppPtTStart);
    this->CorrectOneEnd(&CoincidentSpans::OppPtTEnd, &CoincidentSpans::SetOppPtTEnd);
}

/*
 * Please keep this in sync with debugExpand
 */

/*
 * expand the range by checking adjacent spans for coincidence
 */

/**
 * @brief Grow the overlap to include adjacent matching intervals.
 * @return True when the candidate interval can grow.
 */
bool CoincidentSpans::Expand() {
    bool                expanded   = false;
    const GraphSegment* segment    = CoinPtTStart()->Segment();
    const GraphSegment* oppSegment = OppPtTStart()->Segment();
    do {
        const GraphSpan* start = CoinPtTStart()->Span()->UpCast();
        const GraphSpan* prev  = start->Prev();
        const GraphPtT*  oppPtT;
        if (!prev || !(oppPtT = prev->Contains(oppSegment))) {
            break;
        }
        double midT = (prev->T() + start->T()) / 2;
        if (!segment->IsClose(midT, oppSegment)) {
            break;
        }
        SetStarts(prev->PtT(), oppPtT);
        expanded = true;
    } while (true);
    do {
        const GraphSpanBase* end  = CoinPtTEnd()->Span();
        GraphSpanBase*       next = end->Final() ? nullptr : end->UpCast()->Next();
        if (next && next->Deleted()) {
            break;
        }
        const GraphPtT* oppPtT;
        if (!next || !(oppPtT = next->Contains(oppSegment))) {
            break;
        }
        double midT = (end->T() + next->T()) / 2;
        if (!segment->IsClose(midT, oppSegment)) {
            break;
        }
        SetEnds(next->PtT(), oppPtT);
        expanded = true;
    } while (true);
    return expanded;
}

/*
 * increase the range of this span
 */

/**
 * @brief Advance the endpoint of an existing shared interval.
 * @param coinPtTStart Initial vertex of the primary overlap.
 * @param coinPtTEnd Terminal vertex of the primary overlap.
 * @param oppPtTStart Initial vertex on the opposite interval.
 * @param oppPtTEnd Terminal vertex on the opposite interval.
 * @return True when an adjacent run continues the current overlap.
 */
bool CoincidentSpans::Extend(
    const GraphPtT* coinPtTStart,
    const GraphPtT* coinPtTEnd,
    const GraphPtT* oppPtTStart,
    const GraphPtT* oppPtTEnd) {
    bool result = false;
    if (coin_pt_t_start_->t_ > coinPtTStart->t_ ||
        (this->Flipped() ? opp_pt_t_start_->t_ < oppPtTStart->t_
                         : opp_pt_t_start_->t_ > oppPtTStart->t_)) {
        this->SetStarts(coinPtTStart, oppPtTStart);
        result = true;
    }
    if (coin_pt_t_end_->t_ < coinPtTEnd->t_ ||
        (this->Flipped() ? opp_pt_t_end_->t_ > oppPtTEnd->t_ : opp_pt_t_end_->t_ < oppPtTEnd->t_)) {
        this->SetEnds(coinPtTEnd, oppPtTEnd);
        result = true;
    }
    return result;
}

/*
 * set the range of this span
 */

/**
 * @brief Replace the stored geometry with the supplied components.
 * @param next Successor in traversal order.
 * @param coinPtTStart Initial vertex of the primary overlap.
 * @param coinPtTEnd Terminal vertex of the primary overlap.
 * @param oppPtTStart Initial vertex on the opposite interval.
 * @param oppPtTEnd Terminal vertex on the opposite interval.
 */
void CoincidentSpans::Set(
    CoincidentSpans* next,
    const GraphPtT*  coinPtTStart,
    const GraphPtT*  coinPtTEnd,
    const GraphPtT*  oppPtTStart,
    const GraphPtT*  oppPtTEnd) {
    next_ = next;
    this->SetStarts(coinPtTStart, oppPtTStart);
    this->SetEnds(coinPtTEnd, oppPtTEnd);
}

/*
 * returns true if both points are inside this
 */

/**
 * @brief Check whether the candidate is inside the represented range.
 * @param s First scalar operand.
 * @param e Second scalar operand.
 * @return True when the supplied value lies in the represented range.
 */
bool CoincidentSpans::Contains(const GraphPtT* s, const GraphPtT* e) const {
    if (s->t_ > e->t_) {
        using std::swap;
        swap(s, e);
    }
    if (s->Segment() == coin_pt_t_start_->Segment()) {
        return coin_pt_t_start_->t_ <= s->t_ && e->t_ <= coin_pt_t_end_->t_;
    } else {
        double oppTs = opp_pt_t_start_->t_;
        double oppTe = opp_pt_t_end_->t_;
        if (oppTs > oppTe) {
            using std::swap;
            swap(oppTs, oppTe);
        }
        return oppTs <= s->t_ && e->t_ <= oppTe;
    }
}

/*
 * out of line since this function is referenced by address
 */

/**
 * @brief Access the initial vertex on the opposite overlap interval.
 * @return Borrowed graph point parameter within the current operation.
 */
const GraphPtT* CoincidentSpans::OppPtTStart() const {
    return opp_pt_t_start_;
}

/*
 * out of line since this function is referenced by address
 */

/**
 * @brief Access the terminal vertex on the opposite overlap interval.
 * @return Borrowed graph point parameter within the current operation.
 */
const GraphPtT* CoincidentSpans::OppPtTEnd() const {
    return opp_pt_t_end_;
}

/*
 * A coincident span is unordered if the pairs of points in the main and opposite curves'
 * t values do not ascend or descend. For instance, if a tightly arced quadratic is
 * coincident with another curve, it may intersect it out of order.
 */

/**
 * @brief Test whether both control rays bound the full sweep.
 * @param result Destination for the selected candidate.
 * @return True when both control rays enclose the curve.
 */
bool CoincidentSpans::Ordered(bool* result) const {
    const GraphSpanBase* start = this->CoinPtTStart()->Span();
    const GraphSpanBase* end   = this->CoinPtTEnd()->Span();
    const GraphSpanBase* next  = start->UpCast()->Next();
    if (next == end) {
        *result = true;
        return true;
    }
    bool                flipped  = this->Flipped();
    const GraphSegment* oppSeg   = this->OppPtTStart()->Segment();
    double              oppLastT = opp_pt_t_start_->t_;
    do {
        const GraphPtT* opp = next->Contains(oppSeg);
        if (!opp) {
            return false;
        }
        if ((oppLastT > opp->t_) != flipped) {
            *result = false;
            return true;
        }
        oppLastT = opp->t_;
        if (next == end) {
            break;
        }
        if (!next->UpCastable()) {
            *result = false;
            return true;
        }
        next = next->UpCast()->Next();
    } while (true);
    *result = true;
    return true;
}

/*
 * if there is an existing pair that overlaps the addition, extend it
 */

/**
 * @brief Advance the endpoint of an existing shared interval.
 * @param coinPtTStart Initial vertex of the primary overlap.
 * @param coinPtTEnd Terminal vertex of the primary overlap.
 * @param oppPtTStart Initial vertex on the opposite interval.
 * @param oppPtTEnd Terminal vertex on the opposite interval.
 * @return True when an adjacent run continues the current overlap.
 */
bool GraphCoincidence::Extend(
    const GraphPtT* coinPtTStart,
    const GraphPtT* coinPtTEnd,
    const GraphPtT* oppPtTStart,
    const GraphPtT* oppPtTEnd) {
    CoincidentSpans* test = head_;
    if (!test) {
        return false;
    }
    const GraphSegment* coinSeg = coinPtTStart->Segment();
    const GraphSegment* oppSeg  = oppPtTStart->Segment();
    if (!Ordered(coinPtTStart, oppPtTStart)) {
        using std::swap;
        swap(coinSeg, oppSeg);
        swap(coinPtTStart, oppPtTStart);
        swap(coinPtTEnd, oppPtTEnd);
        if (coinPtTStart->t_ > coinPtTEnd->t_) {
            swap(coinPtTStart, coinPtTEnd);
            swap(oppPtTStart, oppPtTEnd);
        }
    }
    double oppMinT = std::min(oppPtTStart->t_, oppPtTEnd->t_);

    do {
        if (coinSeg != test->CoinPtTStart()->Segment()) {
            continue;
        }
        if (oppSeg != test->OppPtTStart()->Segment()) {
            continue;
        }
        double oTestMinT = std::min(test->OppPtTStart()->t_, test->OppPtTEnd()->t_);
        double oTestMaxT = std::max(test->OppPtTStart()->t_, test->OppPtTEnd()->t_);

        /*
         * if debug check triggers, caller failed to check if extended already exists
         */

        if ((test->CoinPtTStart()->t_ <= coinPtTEnd->t_ &&
             coinPtTStart->t_ <= test->CoinPtTEnd()->t_) ||
            (oTestMinT <= oTestMaxT && oppMinT <= oTestMaxT)) {
            test->Extend(coinPtTStart, coinPtTEnd, oppPtTStart, oppPtTEnd);
            return true;
        }
    } while ((test = test->Next()));
    return false;
}

/*
 * verifies that the coincidence hasn't already been added
 * adds a new coincident pair
 */

/**
 * @brief Incorporate a new contribution into the current arrangement.
 * @param coinPtTStart Initial vertex of the primary overlap.
 * @param coinPtTEnd Terminal vertex of the primary overlap.
 * @param oppPtTStart Initial vertex on the opposite interval.
 * @param oppPtTEnd Terminal vertex on the opposite interval.
 */
void GraphCoincidence::Add(
    GraphPtT* coinPtTStart,
    GraphPtT* coinPtTEnd,
    GraphPtT* oppPtTStart,
    GraphPtT* oppPtTEnd) {
    if (!Ordered(coinPtTStart, oppPtTStart)) {
        if (oppPtTStart->t_ < oppPtTEnd->t_) {
            this->Add(oppPtTStart, oppPtTEnd, coinPtTStart, coinPtTEnd);
        } else {
            this->Add(oppPtTEnd, oppPtTStart, coinPtTEnd, coinPtTStart);
        }
        return;
    }

    /*
     * choose the ptT at the front of the list to track
     */
    coinPtTStart = coinPtTStart->Span()->PtT();
    coinPtTEnd   = coinPtTEnd->Span()->PtT();
    oppPtTStart  = oppPtTStart->Span()->PtT();
    oppPtTEnd    = oppPtTEnd->Span()->PtT();

    CoincidentSpans* coinRec = this->GlobalState()->Allocator()->Make<CoincidentSpans>();
    coinRec->Init();
    coinRec->Set(this->head_, coinPtTStart, coinPtTEnd, oppPtTStart, oppPtTEnd);
    head_ = coinRec;
}

/*
 * description below
 */

/**
 * @brief Track overlaps whose endpoints moved during alignment.
 * @param base Reference crossing used to classify subsequent hits.
 * @param testSpan Candidate interval on the other curve.
 * @return True when all displaced endpoints could be reconciled.
 */
bool GraphCoincidence::AddEndMovedSpans(const GraphSpan* base, const GraphSpanBase* testSpan) {
    const GraphPtT*     testPtT = testSpan->PtT();
    const GraphPtT*     stopPtT = testPtT;
    const GraphSegment* baseSeg = base->Segment();

    /*
     * this is 100 times larger than the debugLoopLimit test
     */
    int escapeHatch = 100000;
    while ((testPtT = testPtT->Next()) != stopPtT) {
        if (--escapeHatch <= 0) {
            /*
             * if triggered (likely by a fuzz-generated test) too complex to succeed
             */
            return false;
        }
        const GraphSegment* testSeg = testPtT->Segment();
        if (testPtT->Deleted()) {
            continue;
        }
        if (testSeg == baseSeg) {
            continue;
        }
        if (testPtT->Span()->PtT() != testPtT) {
            continue;
        }
        if (this->Contains(baseSeg, testSeg, testPtT->t_)) {
            continue;
        }

        /*
         * intersect perp with base->PtT() with testPtT->Segment()
         */
        DoubleVector      dxdy = baseSeg->DSlopeAtT(base->T());
        const FloatPoint& pt   = base->Pt();
        DLine             ray  = {
            {{pt.x_, pt.y_}, {pt.x_ + dxdy.y_, pt.y_ - dxdy.x_}}
        };
        Intersections i;
        (*kCurveIntersectRay[testSeg->Verb()])(testSeg->Pts(), testSeg->Weight(), ray, &i);
        for (int index = 0; index < i.Used(); ++index) {
            double t = i[0][index];
            if (!Between(0, t, 1)) {
                continue;
            }
            DoublePoint oppPt = i.Pt(index);
            if (!oppPt.ApproximatelyEqual(pt)) {
                continue;
            }
            GraphSegment* writableSeg = const_cast<GraphSegment*>(testSeg);
            GraphPtT*     oppStart    = writableSeg->AddT(t);
            if (oppStart == testPtT) {
                continue;
            }
            GraphSpan* writableBase = const_cast<GraphSpan*>(base);
            oppStart->Span()->AddOpp(writableBase);
            if (oppStart->Deleted()) {
                continue;
            }
            GraphSegment* coinSeg = base->Segment();
            GraphSegment* oppSeg  = oppStart->Segment();
            double        coinTs, coinTe, oppTs, oppTe;
            if (Ordered(coinSeg, oppSeg)) {
                coinTs = base->T();
                coinTe = testSpan->T();
                oppTs  = oppStart->t_;
                oppTe  = testPtT->t_;
            } else {
                using std::swap;
                swap(coinSeg, oppSeg);
                coinTs = oppStart->t_;
                coinTe = testPtT->t_;
                oppTs  = base->T();
                oppTe  = testSpan->T();
            }
            if (coinTs > coinTe) {
                using std::swap;
                swap(coinTs, coinTe);
                swap(oppTs, oppTe);
            }
            bool added;
            if (!this->AddOrOverlap(coinSeg, oppSeg, coinTs, coinTe, oppTs, oppTe, &added)) {
                return false;
            }
        }
    }
    return true;
}

/*
 * description below
 */

/**
 * @brief Track overlaps whose endpoints moved during alignment.
 * @param ptT Position paired with its source parameter.
 * @return True when all displaced endpoints could be reconciled.
 */
bool GraphCoincidence::AddEndMovedSpans(const GraphPtT* ptT) {
    if (!ptT->Span()->UpCastable()) {
        return false;
    }
    const GraphSpan* base = ptT->Span()->UpCast();
    const GraphSpan* prev = base->Prev();
    if (!prev) {
        return false;
    }
    if (!prev->IsCanceled()) {
        if (!this->AddEndMovedSpans(base, base->Prev())) {
            return false;
        }
    }
    if (!base->IsCanceled()) {
        if (!this->AddEndMovedSpans(base, base->Next())) {
            return false;
        }
    }
    return true;
}

/*
 * If A is coincident with B and B includes an endpoint, and A's matching point
 *     is not the endpoint (i.e., there's an implied line connecting B-end and A)
 *     then assume that the same implied line may intersect another curve close to B.
 *     Since we only care about coincidence that was undetected, look at the
 *     ptT list on B-segment adjacent to the B-end/A ptT loop (not in the loop, but
 *     next door) and see if the A matching point is close enough to form another
 *     coincident pair. If so, check for a new coincident span between B-end/A ptT loop
 *     and the adjacent ptT loop.
 */

/**
 * @brief Track overlaps whose endpoints moved during alignment.
 * @return True when all displaced endpoints could be reconciled.
 */
bool GraphCoincidence::AddEndMovedSpans() {
    CoincidentSpans* span = head_;
    if (!span) {
        return true;
    }
    top_  = span;
    head_ = nullptr;
    do {
        if (span->CoinPtTStart()->pt_ != span->OppPtTStart()->pt_) {
            if (1 == span->CoinPtTStart()->t_) {
                return false;
            }
            bool onEnd  = span->CoinPtTStart()->t_ == 0;
            bool oOnEnd = ZeroOrOne(span->OppPtTStart()->t_);
            if (onEnd) {
                /*
                 * if both are on end, any nearby intersect was already found
                 */
                if (!oOnEnd) {
                    if (!this->AddEndMovedSpans(span->OppPtTStart())) {
                        return false;
                    }
                }
            } else if (oOnEnd) {
                if (!this->AddEndMovedSpans(span->CoinPtTStart())) {
                    return false;
                }
            }
        }
        if (span->CoinPtTEnd()->pt_ != span->OppPtTEnd()->pt_) {
            bool onEnd  = span->CoinPtTEnd()->t_ == 1;
            bool oOnEnd = ZeroOrOne(span->OppPtTEnd()->t_);
            if (onEnd) {
                if (!oOnEnd) {
                    if (!this->AddEndMovedSpans(span->OppPtTEnd())) {
                        return false;
                    }
                }
            } else if (oOnEnd) {
                if (!this->AddEndMovedSpans(span->CoinPtTEnd())) {
                    return false;
                }
            }
        }
    } while ((span = span->Next()));
    this->RestoreHead();
    return true;
}

/*
 * Please keep this in sync with debugAddExpanded
 */

/*
 * for each coincident pair, match the spans
 * if the spans don't match, add the missing pt to the segment and loop it in the opposite span
 */

/**
 * @brief Extend the registry with an enlarged shared interval.
 * @return True when the extended overlap was accepted.
 */
bool GraphCoincidence::AddExpanded() {
    CoincidentSpans* coin = this->head_;
    if (!coin) {
        return true;
    }
    do {
        const GraphPtT* startPtT  = coin->CoinPtTStart();
        const GraphPtT* oStartPtT = coin->OppPtTStart();
        double          priorT    = startPtT->t_;
        double          oPriorT   = oStartPtT->t_;
        if (!startPtT->Contains(oStartPtT)) {
            return false;
        }

        const GraphSpanBase* start  = startPtT->Span();
        const GraphSpanBase* oStart = oStartPtT->Span();
        const GraphSpanBase* end    = coin->CoinPtTEnd()->Span();
        const GraphSpanBase* oEnd   = coin->OppPtTEnd()->Span();
        if (oEnd->Deleted()) {
            return false;
        }
        if (!start->UpCastable()) {
            return false;
        }
        const GraphSpanBase* test = start->UpCast()->Next();
        if (!coin->Flipped() && !oStart->UpCastable()) {
            return false;
        }
        const GraphSpanBase* oTest = coin->Flipped() ? oStart->Prev() : oStart->UpCast()->Next();
        if (!oTest) {
            return false;
        }
        GraphSegment* seg  = start->Segment();
        GraphSegment* oSeg = oStart->Segment();
        while (test != end || oTest != oEnd) {
            const GraphPtT* containedOpp  = test->PtT()->Contains(oSeg);
            const GraphPtT* containedThis = oTest->PtT()->Contains(seg);
            if (!containedOpp || !containedThis) {
                /*
                 * choose the ends, or the first common pt-t list shared by both
                 */
                double nextT, oNextT;
                if (containedOpp) {
                    nextT  = test->T();
                    oNextT = containedOpp->t_;
                } else if (containedThis) {
                    nextT  = containedThis->t_;
                    oNextT = oTest->T();
                } else {
                    /*
                     * iterate through until a pt-t list found that contains the other
                     */
                    const GraphSpanBase* walk = test;
                    const GraphPtT*      walkOpp;
                    do {
                        if (!walk->UpCastable()) {
                            return false;
                        }
                        walk = walk->UpCast()->Next();
                    } while (!(walkOpp = walk->PtT()->Contains(oSeg)) &&
                             walk != coin->CoinPtTEnd()->Span());
                    if (!walkOpp) {
                        return false;
                    }
                    nextT  = walk->T();
                    oNextT = walkOpp->t_;
                }

                /*
                 * use t ranges to guess which one is missing
                 */
                double startRange = nextT - priorT;
                if (!startRange) {
                    return false;
                }
                double startPart   = (test->T() - priorT) / startRange;
                double oStartRange = oNextT - oPriorT;
                if (!oStartRange) {
                    return false;
                }
                double oStartPart = (oTest->T() - oPriorT) / oStartRange;
                if (startPart == oStartPart) {
                    return false;
                }
                bool addToOpp =
                    !containedOpp && !containedThis ? startPart < oStartPart : !!containedThis;
                bool startOver = false;
                bool success =
                    addToOpp
                        ? oSeg->AddExpanded(oPriorT + oStartRange * startPart, test, &startOver)
                        : seg->AddExpanded(priorT + startRange * oStartPart, oTest, &startOver);
                if (!success) {
                    return false;
                }
                if (startOver) {
                    test  = start;
                    oTest = oStart;
                }
                end  = coin->CoinPtTEnd()->Span();
                oEnd = coin->OppPtTEnd()->Span();
            }
            if (test != end) {
                if (!test->UpCastable()) {
                    return false;
                }
                priorT = test->T();
                test   = test->UpCast()->Next();
            }
            if (oTest != oEnd) {
                oPriorT = oTest->T();
                if (coin->Flipped()) {
                    oTest = oTest->Prev();
                } else {
                    if (!oTest->UpCastable()) {
                        return false;
                    }
                    oTest = oTest->UpCast()->Next();
                }
                if (!oTest) {
                    return false;
                }
            }
        }
    } while ((coin = coin->Next()));
    return true;
}

/*
 * given a t span, map the same range on the coincident span
 */

/*
 * the curves may not scale linearly, so interpolation may only happen within known points
 * remap over1s, over1e, cointPtTStart, coinPtTEnd to smallest range that captures over1s
 * then repeat to capture over1e
 */

/**
 * @brief Compute the parameter limits of the current fragment.
 * @param overS Start of the common interval.
 * @param t Normalized curve parameter.
 * @param coinSeg Primary segment of the shared run.
 * @return Limits of the current parameter interval.
 */
double GraphCoincidence::TRange(const GraphPtT* overS, double t, const GraphSegment* coinSeg) {
    const GraphSpanBase* work       = overS->Span();
    const GraphPtT*      foundStart = nullptr;
    const GraphPtT*      foundEnd   = nullptr;
    const GraphPtT*      coinStart  = nullptr;
    const GraphPtT*      coinEnd    = nullptr;
    do {
        const GraphPtT* contained = work->Contains(coinSeg);
        if (!contained) {
            if (work->Final()) {
                break;
            }
            continue;
        }
        if (work->T() <= t) {
            coinStart  = contained;
            foundStart = work->PtT();
        }
        if (work->T() >= t) {
            coinEnd  = contained;
            foundEnd = work->PtT();
            break;
        }

    } while ((work = work->UpCast()->Next()));
    if (!coinStart || !coinEnd) {
        return 1;
    }

    /*
     * while overS->t_ <=t and overS contains coinSeg
     */
    double denom  = foundEnd->t_ - foundStart->t_;
    double sRatio = denom ? (t - foundStart->t_) / denom : 1;
    return coinStart->t_ + (coinEnd->t_ - coinStart->t_) * sRatio;
}

/**
 * @brief Check for common parameter ranges.
 * @param check Candidate vertex to locate in the incidence ring.
 * @param coinSeg Primary segment of the shared run.
 * @param oppSeg Other segment of the shared run.
 * @param coinTs Initial parameter of the primary overlap.
 * @param coinTe Final parameter of the primary overlap.
 * @param oppTs Initial parameter of the opposite overlap.
 * @param oppTe Final parameter of the opposite overlap.
 * @param overlaps Shared intervals requiring further processing.
 * @return True when the candidate ranges overlap.
 */
bool GraphCoincidence::CheckOverlap(
    CoincidentSpans*          check,
    const GraphSegment*       coinSeg,
    const GraphSegment*       oppSeg,
    double                    coinTs,
    double                    coinTe,
    double                    oppTs,
    double                    oppTe,
    Buffer<CoincidentSpans*>* overlaps) const {
    if (!Ordered(coinSeg, oppSeg)) {
        if (oppTs < oppTe) {
            return this->CheckOverlap(
                check, oppSeg, coinSeg, oppTs, oppTe, coinTs, coinTe, overlaps);
        }
        return this->CheckOverlap(check, oppSeg, coinSeg, oppTe, oppTs, coinTe, coinTs, overlaps);
    }
    bool swapOpp = oppTs > oppTe;
    if (swapOpp) {
        using std::swap;
        swap(oppTs, oppTe);
    }
    do {
        if (check->CoinPtTStart()->Segment() != coinSeg) {
            continue;
        }
        if (check->OppPtTStart()->Segment() != oppSeg) {
            continue;
        }
        double checkTs     = check->CoinPtTStart()->t_;
        double checkTe     = check->CoinPtTEnd()->t_;
        bool   coinOutside = coinTe < checkTs || coinTs > checkTe;
        double oCheckTs    = check->OppPtTStart()->t_;
        double oCheckTe    = check->OppPtTEnd()->t_;
        if (swapOpp) {
            if (oCheckTs <= oCheckTe) {
                return false;
            }
            using std::swap;
            swap(oCheckTs, oCheckTe);
        }
        bool oppOutside = oppTe < oCheckTs || oppTs > oCheckTe;
        if (coinOutside && oppOutside) {
            continue;
        }
        bool coinInside = coinTe <= checkTe && coinTs >= checkTs;
        bool oppInside  = oppTe <= oCheckTe && oppTs >= oCheckTs;

        /*
         * already included, do nothing
         */
        if (coinInside && oppInside) {
            return false;
        }
        *overlaps->Append() = check;
    } while ((check = check->Next()));
    return true;
}

/*
 * Please keep this in sync with debugAddIfMissing()
 */

/*
 * note that over1s, over1e, over2s, over2e are ordered
 */

/**
 * @brief Include an implied overlap only if it has no existing record.
 * @param over1s Initial location of the first overlapping run.
 * @param over2s Initial location of the second overlapping run.
 * @param tStart Lower limit of the parameter interval.
 * @param tEnd Upper limit of the parameter interval.
 * @param coinSeg Primary segment of the shared run.
 * @param oppSeg Other segment of the shared run.
 * @param added Receives whether this pass inserted an overlap.
 * @return True when the shared interval is represented consistently.
 */
bool GraphCoincidence::AddIfMissing(
    const GraphPtT* over1s,
    const GraphPtT* over2s,
    double          tStart,
    double          tEnd,
    GraphSegment*   coinSeg,
    GraphSegment*   oppSeg,
    bool*           added) {
    double coinTs, coinTe, oppTs, oppTe;
    coinTs                          = TRange(over1s, tStart, coinSeg);
    coinTe                          = TRange(over1s, tEnd, coinSeg);
    GraphSpanBase::Collapsed result = coinSeg->CheckCollapse(coinTs, coinTe);
    if (GraphSpanBase::Collapsed::STATE_NO != result) {
        return GraphSpanBase::Collapsed::STATE_YES == result;
    }
    oppTs  = TRange(over2s, tStart, oppSeg);
    oppTe  = TRange(over2s, tEnd, oppSeg);
    result = oppSeg->CheckCollapse(oppTs, oppTe);
    if (GraphSpanBase::Collapsed::STATE_NO != result) {
        return GraphSpanBase::Collapsed::STATE_YES == result;
    }
    if (coinTs > coinTe) {
        using std::swap;
        swap(coinTs, coinTe);
        swap(oppTs, oppTe);
    }
    (void)this->AddOrOverlap(coinSeg, oppSeg, coinTs, coinTe, oppTs, oppTe, added);
    return true;
}

/*
 * Please keep this in sync with debugAddOrOverlap()
 */

/*
 * If this is called by AddEndMovedSpans(), a returned false propogates out to an abort.
 * If this is called by AddIfMissing(), a returned false indicates there was nothing to add
 */

/**
 * @brief Merge an intersecting run or register a separate overlap.
 * @param coinSeg Primary segment of the shared run.
 * @param oppSeg Other segment of the shared run.
 * @param coinTs Initial parameter of the primary overlap.
 * @param coinTe Final parameter of the primary overlap.
 * @param oppTs Initial parameter of the opposite overlap.
 * @param oppTe Final parameter of the opposite overlap.
 * @param added Receives whether this pass inserted an overlap.
 * @return True when the overlap could be recorded or merged.
 */
bool GraphCoincidence::AddOrOverlap(
    GraphSegment* coinSeg,
    GraphSegment* oppSeg,
    double        coinTs,
    double        coinTe,
    double        oppTs,
    double        oppTe,
    bool*         added) {
    Buffer<CoincidentSpans*> overlaps;
    if (!top_) {
        return false;
    }
    if (!this->CheckOverlap(top_, coinSeg, oppSeg, coinTs, coinTe, oppTs, oppTe, &overlaps)) {
        return true;
    }
    if (head_ &&
        !this->CheckOverlap(head_, coinSeg, oppSeg, coinTs, coinTe, oppTs, oppTe, &overlaps)) {
        return true;
    }
    CoincidentSpans* overlap = !overlaps.empty() ? overlaps[0] : nullptr;

    /*
     * combine overlaps before continuing
     */
    for (int index = 1; index < overlaps.size(); ++index) {
        CoincidentSpans* test = overlaps[index];
        if (overlap->CoinPtTStart()->t_ > test->CoinPtTStart()->t_) {
            overlap->SetCoinPtTStart(test->CoinPtTStart());
        }
        if (overlap->CoinPtTEnd()->t_ < test->CoinPtTEnd()->t_) {
            overlap->SetCoinPtTEnd(test->CoinPtTEnd());
        }
        if (overlap->Flipped() ? overlap->OppPtTStart()->t_ < test->OppPtTStart()->t_
                               : overlap->OppPtTStart()->t_ > test->OppPtTStart()->t_) {
            overlap->SetOppPtTStart(test->OppPtTStart());
        }
        if (overlap->Flipped() ? overlap->OppPtTEnd()->t_ > test->OppPtTEnd()->t_
                               : overlap->OppPtTEnd()->t_ < test->OppPtTEnd()->t_) {
            overlap->SetOppPtTEnd(test->OppPtTEnd());
        }
        if (!head_ || !this->Release(&head_, test)) {
            (this->Release(&top_, test));
        }
    }
    const GraphPtT* cs = coinSeg->Existing(coinTs, oppSeg);
    const GraphPtT* ce = coinSeg->Existing(coinTe, oppSeg);
    if (overlap && cs && ce && overlap->Contains(cs, ce)) {
        return true;
    }
    if (cs == ce && cs) {
        return false;
    }
    const GraphPtT* os = oppSeg->Existing(oppTs, coinSeg);
    const GraphPtT* oe = oppSeg->Existing(oppTe, coinSeg);
    if (overlap && os && oe && overlap->Contains(os, oe)) {
        return true;
    }
    if (cs && cs->Deleted()) {
        return false;
    }
    if (os && os->Deleted()) {
        return false;
    }
    if (ce && ce->Deleted()) {
        return false;
    }
    if (oe && oe->Deleted()) {
        return false;
    }
    const GraphPtT* csExisting = !cs ? coinSeg->Existing(coinTs, nullptr) : nullptr;
    const GraphPtT* ceExisting = !ce ? coinSeg->Existing(coinTe, nullptr) : nullptr;
    if (csExisting && csExisting == ceExisting) {
        return false;
    }

    /*
     * FAIL_IF(csExisting && (csExisting == ce ||
     * csExisting->Contains(ceExisting ? ceExisting : ce)));
     */
    if (ceExisting && (ceExisting == cs || ceExisting->Contains(csExisting ? csExisting : cs))) {
        return false;
    }
    const GraphPtT* osExisting = !os ? oppSeg->Existing(oppTs, nullptr) : nullptr;
    const GraphPtT* oeExisting = !oe ? oppSeg->Existing(oppTe, nullptr) : nullptr;
    if (osExisting && osExisting == oeExisting) {
        return false;
    }
    if (osExisting && (osExisting == oe || osExisting->Contains(oeExisting ? oeExisting : oe))) {
        return false;
    }
    if (oeExisting && (oeExisting == os || oeExisting->Contains(osExisting ? osExisting : os))) {
        return false;
    }

    /*
     * extra line in debug code
     */
    if (!cs || !os) {
        GraphPtT* csWritable = cs ? const_cast<GraphPtT*>(cs) : coinSeg->AddT(coinTs);
        if (csWritable == ce) {
            return true;
        }
        GraphPtT* osWritable = os ? const_cast<GraphPtT*>(os) : oppSeg->AddT(oppTs);
        if (!csWritable || !osWritable) {
            return false;
        }
        csWritable->Span()->AddOpp(osWritable->Span());
        cs = csWritable;
        os = osWritable->Active();
        if (!os) {
            return false;
        }
        if ((ce && ce->Deleted()) || (oe && oe->Deleted())) {
            return false;
        }
    }
    if (!ce || !oe) {
        GraphPtT* ceWritable = ce ? const_cast<GraphPtT*>(ce) : coinSeg->AddT(coinTe);
        GraphPtT* oeWritable = oe ? const_cast<GraphPtT*>(oe) : oppSeg->AddT(oppTe);
        if (!ceWritable->Span()->AddOpp(oeWritable->Span())) {
            return false;
        }
        ce = ceWritable;
        oe = oeWritable;
    }
    if (cs->Deleted()) {
        return false;
    }
    if (os->Deleted()) {
        return false;
    }
    if (ce->Deleted()) {
        return false;
    }
    if (oe->Deleted()) {
        return false;
    }
    if (cs->Contains(ce) || os->Contains(oe)) {
        return false;
    }
    bool result = true;
    if (overlap) {
        if (overlap->CoinPtTStart()->Segment() == coinSeg) {
            result = overlap->Extend(cs, ce, os, oe);
        } else {
            if (os->t_ > oe->t_) {
                using std::swap;
                swap(cs, ce);
                swap(os, oe);
            }
            result = overlap->Extend(os, oe, cs, ce);
        }
    } else {
        this->Add(cs, ce, os, oe);
    }
    if (result) {
        *added = true;
    }
    return true;
}

/*
 * Please keep this in sync with debugAddMissing()
 */

/*
 * detects overlaps of different coincident runs on same segment
 */

/*
 * does not detect overlaps for pairs without any segments in common
 */

/*
 * returns true if caller should loop again
 */

/**
 * @brief Infer additional shared intervals from known overlap pairs.
 * @param added Receives whether this pass inserted an overlap.
 * @return True when the missing overlaps could be resolved.
 */
bool GraphCoincidence::AddMissing(bool* added) {
    CoincidentSpans* outer = head_;
    *added                 = false;
    if (!outer) {
        return true;
    }
    top_  = outer;
    head_ = nullptr;
    do {
        /*
         * addifmissing can modify the list that this is walking
         * save head so that walker can iterate over old data unperturbed
         * addifmissing adds to head freely then add saved head in the end
         */
        const GraphPtT* ocs = outer->CoinPtTStart();
        if (ocs->Deleted()) {
            return false;
        }
        const GraphSegment* outerCoin = ocs->Segment();
        if (outerCoin->Done()) {
            return false;
        }
        const GraphPtT* oos = outer->OppPtTStart();
        if (oos->Deleted()) {
            return true;
        }
        const GraphSegment* outerOpp = oos->Segment();

        GraphSegment*    outerCoinWritable = const_cast<GraphSegment*>(outerCoin);
        GraphSegment*    outerOppWritable  = const_cast<GraphSegment*>(outerOpp);
        CoincidentSpans* inner             = outer;
        while ((inner = inner->Next())) {
            double          overS, overE;
            const GraphPtT* ics = inner->CoinPtTStart();
            if (ics->Deleted()) {
                return false;
            }
            const GraphSegment* innerCoin = ics->Segment();
            if (innerCoin->Done()) {
                return false;
            }
            const GraphPtT* ios = inner->OppPtTStart();
            if (ios->Deleted()) {
                return false;
            }
            const GraphSegment* innerOpp = ios->Segment();

            GraphSegment* innerCoinWritable = const_cast<GraphSegment*>(innerCoin);
            GraphSegment* innerOppWritable  = const_cast<GraphSegment*>(innerOpp);
            if (outerCoin == innerCoin) {
                const GraphPtT* oce = outer->CoinPtTEnd();
                if (oce->Deleted()) {
                    return true;
                }
                const GraphPtT* ice = inner->CoinPtTEnd();
                if (ice->Deleted()) {
                    return false;
                }
                if (outerOpp != innerOpp && this->Overlap(ocs, oce, ics, ice, &overS, &overE)) {
                    if (!this->AddIfMissing(
                            ocs->Starter(oce),
                            ics->Starter(ice),
                            overS,
                            overE,
                            outerOppWritable,
                            innerOppWritable,
                            added)) {
                        return false;
                    }
                }
            } else if (outerCoin == innerOpp) {
                const GraphPtT* oce = outer->CoinPtTEnd();
                if (oce->Deleted()) {
                    return false;
                }
                const GraphPtT* ioe = inner->OppPtTEnd();
                if (ioe->Deleted()) {
                    return false;
                }
                if (outerOpp != innerCoin && this->Overlap(ocs, oce, ios, ioe, &overS, &overE)) {
                    if (!this->AddIfMissing(
                            ocs->Starter(oce),
                            ios->Starter(ioe),
                            overS,
                            overE,
                            outerOppWritable,
                            innerCoinWritable,
                            added)) {
                        return false;
                    }
                }
            } else if (outerOpp == innerCoin) {
                const GraphPtT* ooe = outer->OppPtTEnd();
                if (ooe->Deleted()) {
                    return false;
                }
                const GraphPtT* ice = inner->CoinPtTEnd();
                if (ice->Deleted()) {
                    return false;
                }

                if (this->Overlap(oos, ooe, ics, ice, &overS, &overE)) {
                    if (!this->AddIfMissing(
                            oos->Starter(ooe),
                            ics->Starter(ice),
                            overS,
                            overE,
                            outerCoinWritable,
                            innerOppWritable,
                            added)) {
                        return false;
                    }
                }
            } else if (outerOpp == innerOpp) {
                const GraphPtT* ooe = outer->OppPtTEnd();
                if (ooe->Deleted()) {
                    return false;
                }
                const GraphPtT* ioe = inner->OppPtTEnd();
                if (ioe->Deleted()) {
                    return true;
                }

                if (this->Overlap(oos, ooe, ios, ioe, &overS, &overE)) {
                    if (!this->AddIfMissing(
                            oos->Starter(ooe),
                            ios->Starter(ioe),
                            overS,
                            overE,
                            outerCoinWritable,
                            innerCoinWritable,
                            added)) {
                        return false;
                    }
                }
            }
        }
    } while ((outer = outer->Next()));
    this->RestoreHead();
    return true;
}

/**
 * @brief Record a shared parameter interval on the two curves.
 * @param seg1 First contributing segment.
 * @param seg1o Opposite segment of the first pair.
 * @param seg2 Second contributing segment.
 * @param seg2o Opposite segment of the second pair.
 * @param overS Start of the common interval.
 * @param overE End of the common interval.
 * @return True when the matching ranges could be paired.
 */
bool GraphCoincidence::AddOverlap(
    const GraphSegment* seg1,
    const GraphSegment* seg1o,
    const GraphSegment* seg2,
    const GraphSegment* seg2o,
    const GraphPtT*     overS,
    const GraphPtT*     overE) {
    const GraphPtT* s1 = overS->Find(seg1);
    const GraphPtT* e1 = overE->Find(seg1);
    if (!s1) {
        return false;
    }
    if (!e1) {
        return false;
    }
    if (!s1->Starter(e1)->Span()->UpCast()->WindValue()) {
        s1 = overS->Find(seg1o);
        e1 = overE->Find(seg1o);
        if (!s1) {
            return false;
        }
        if (!e1) {
            return false;
        }
        if (!s1->Starter(e1)->Span()->UpCast()->WindValue()) {
            return true;
        }
    }
    const GraphPtT* s2 = overS->Find(seg2);
    const GraphPtT* e2 = overE->Find(seg2);
    if (!s2) {
        return false;
    }
    if (!e2) {
        return false;
    }
    if (!s2->Starter(e2)->Span()->UpCast()->WindValue()) {
        s2 = overS->Find(seg2o);
        e2 = overE->Find(seg2o);
        if (!s2) {
            return false;
        }
        if (!e2) {
            return false;
        }
        if (!s2->Starter(e2)->Span()->UpCast()->WindValue()) {
            return true;
        }
    }
    if (s1->Segment() == s2->Segment()) {
        return true;
    }
    if (s1->t_ > e1->t_) {
        using std::swap;
        swap(s1, e1);
        swap(s2, e2);
    }
    this->Add(s1, e1, s2, e2);
    return true;
}

/**
 * @brief Check whether the candidate is inside the represented range.
 * @param seg Source segment currently being classified.
 * @param opp Corresponding geometry on the other side of the contact.
 * @param oppT Normalized parameter on the opposite curve.
 * @return True when the supplied value lies in the represented range.
 */
bool GraphCoincidence::Contains(const GraphSegment* seg, const GraphSegment* opp, double oppT)
    const {
    if (this->Contains(head_, seg, opp, oppT)) {
        return true;
    }
    if (this->Contains(top_, seg, opp, oppT)) {
        return true;
    }
    return false;
}

/**
 * @brief Check whether the candidate is inside the represented range.
 * @param coin Shared run under examination.
 * @param seg Source segment currently being classified.
 * @param opp Corresponding geometry on the other side of the contact.
 * @param oppT Normalized parameter on the opposite curve.
 * @return True when the supplied value lies in the represented range.
 */
bool GraphCoincidence::Contains(
    const CoincidentSpans* coin,
    const GraphSegment*    seg,
    const GraphSegment*    opp,
    double                 oppT) const {
    if (!coin) {
        return false;
    }
    do {
        if (coin->CoinPtTStart()->Segment() == seg && coin->OppPtTStart()->Segment() == opp &&
            Between(coin->OppPtTStart()->t_, oppT, coin->OppPtTEnd()->t_)) {
            return true;
        }
        if (coin->OppPtTStart()->Segment() == seg && coin->CoinPtTStart()->Segment() == opp &&
            Between(coin->CoinPtTStart()->t_, oppT, coin->CoinPtTEnd()->t_)) {
            return true;
        }
    } while ((coin = coin->Next()));
    return false;
}

/**
 * @brief Check whether the candidate is inside the represented range.
 * @param coinPtTStart Initial vertex of the primary overlap.
 * @param coinPtTEnd Terminal vertex of the primary overlap.
 * @param oppPtTStart Initial vertex on the opposite interval.
 * @param oppPtTEnd Terminal vertex on the opposite interval.
 * @return True when the supplied value lies in the represented range.
 */
bool GraphCoincidence::Contains(
    const GraphPtT* coinPtTStart,
    const GraphPtT* coinPtTEnd,
    const GraphPtT* oppPtTStart,
    const GraphPtT* oppPtTEnd) const {
    const CoincidentSpans* test = head_;
    if (!test) {
        return false;
    }
    const GraphSegment* coinSeg = coinPtTStart->Segment();
    const GraphSegment* oppSeg  = oppPtTStart->Segment();
    if (!Ordered(coinPtTStart, oppPtTStart)) {
        using std::swap;
        swap(coinSeg, oppSeg);
        swap(coinPtTStart, oppPtTStart);
        swap(coinPtTEnd, oppPtTEnd);
        if (coinPtTStart->t_ > coinPtTEnd->t_) {
            swap(coinPtTStart, coinPtTEnd);
            swap(oppPtTStart, oppPtTEnd);
        }
    }
    double oppMinT = std::min(oppPtTStart->t_, oppPtTEnd->t_);
    double oppMaxT = std::max(oppPtTStart->t_, oppPtTEnd->t_);
    do {
        if (coinSeg != test->CoinPtTStart()->Segment()) {
            continue;
        }
        if (coinPtTStart->t_ < test->CoinPtTStart()->t_) {
            continue;
        }
        if (coinPtTEnd->t_ > test->CoinPtTEnd()->t_) {
            continue;
        }
        if (oppSeg != test->OppPtTStart()->Segment()) {
            continue;
        }
        if (oppMinT < std::min(test->OppPtTStart()->t_, test->OppPtTEnd()->t_)) {
            continue;
        }
        if (oppMaxT > std::max(test->OppPtTStart()->t_, test->OppPtTEnd()->t_)) {
            continue;
        }
        return true;
    } while ((test = test->Next()));
    return false;
}

/**
 * @brief Reconcile both endpoints after overlap splitting.
 */
void GraphCoincidence::CorrectEnds() {
    CoincidentSpans* coin = head_;
    if (!coin) {
        return;
    }
    do {
        coin->CorrectEnds();
    } while ((coin = coin->Next()));
}

/*
 * walk span sets in parallel, moving winding from one to the other
 */

/**
 * @brief Combine signed contributions along coincident runs.
 * @return True when all overlapping contributions could be reconciled.
 */
bool GraphCoincidence::Apply() {
    CoincidentSpans* coin = head_;
    if (!coin) {
        return true;
    }
    do {
        GraphSpanBase* startSpan = coin->CoinPtTStartWritable()->Span();
        if (!startSpan->UpCastable()) {
            return false;
        }
        GraphSpan* start = startSpan->UpCast();
        if (start->Deleted()) {
            continue;
        }
        const GraphSpanBase* end = coin->CoinPtTEnd()->Span();
        if (start != start->Starter(end)) {
            return false;
        }
        bool           flipped = coin->Flipped();
        GraphSpanBase* oStartBase =
            (flipped ? coin->OppPtTEndWritable() : coin->OppPtTStartWritable())->Span();
        if (!oStartBase->UpCastable()) {
            return false;
        }
        GraphSpan* oStart = oStartBase->UpCast();
        if (oStart->Deleted()) {
            continue;
        }
        const GraphSpanBase* oEnd = (flipped ? coin->OppPtTStart() : coin->OppPtTEnd())->Span();

        GraphSegment* segment     = start->Segment();
        GraphSegment* oSegment    = oStart->Segment();
        bool          operandSwap = segment->Operand() != oSegment->Operand();
        if (flipped) {
            if (oEnd->Deleted()) {
                continue;
            }
            do {
                GraphSpanBase* oNext = oStart->Next();
                if (oNext == oEnd) {
                    break;
                }
                if (!oNext->UpCastable()) {
                    return false;
                }
                oStart = oNext->UpCast();
            } while (true);
        }
        do {
            int windValue  = start->WindValue();
            int oppValue   = start->OppValue();
            int oWindValue = oStart->WindValue();
            int oOppValue  = oStart->OppValue();

            /*
             * winding values are added or subtracted depending on direction and wind type
             * same or opposite values are summed depending on the operand value
             */
            int windDiff  = operandSwap ? oOppValue : oWindValue;
            int oWindDiff = operandSwap ? oppValue : windValue;
            if (!flipped) {
                windDiff  = -windDiff;
                oWindDiff = -oWindDiff;
            }
            bool addToStart = windValue && (windValue > windDiff ||
                                            (windValue == windDiff && oWindValue <= oWindDiff));
            if (addToStart ? start->Done() : oStart->Done()) {
                addToStart ^= true;
            }
            if (addToStart) {
                if (operandSwap) {
                    using std::swap;
                    swap(oWindValue, oOppValue);
                }
                if (flipped) {
                    windValue -= oWindValue;
                    oppValue -= oOppValue;
                } else {
                    windValue += oWindValue;
                    oppValue += oOppValue;
                }
                if (segment->IsXor()) {
                    windValue &= 1;
                }
                if (segment->OppXor()) {
                    oppValue &= 1;
                }
                oWindValue = oOppValue = 0;
            } else {
                if (operandSwap) {
                    using std::swap;
                    swap(windValue, oppValue);
                }
                if (flipped) {
                    oWindValue -= windValue;
                    oOppValue -= oppValue;
                } else {
                    oWindValue += windValue;
                    oOppValue += oppValue;
                }
                if (oSegment->IsXor()) {
                    oWindValue &= 1;
                }
                if (oSegment->OppXor()) {
                    oOppValue &= 1;
                }
                windValue = oppValue = 0;
            }
            if (windValue <= -1) {
                return false;
            }
            start->SetWindValue(windValue);
            start->SetOppValue(oppValue);
            if (oWindValue <= -1) {
                return false;
            }
            oStart->SetWindValue(oWindValue);
            oStart->SetOppValue(oOppValue);
            if (!windValue && !oppValue) {
                segment->MarkDone(start);
            }
            if (!oWindValue && !oOppValue) {
                oSegment->MarkDone(oStart);
            }
            GraphSpanBase* next  = start->Next();
            GraphSpanBase* oNext = flipped ? oStart->Prev() : oStart->Next();
            if (next == end) {
                break;
            }
            if (!next->UpCastable()) {
                return false;
            }
            start = next->UpCast();

            /*
             * if the opposite ran out too soon, just reuse the last span
             */
            if (!oNext || !oNext->UpCastable()) {
                oNext = oStart;
            }
            oStart = oNext->UpCast();
        } while (true);
    } while ((coin = coin->Next()));
    return true;
}

/*
 * Please keep this in sync with debugRelease()
 */

/**
 * @brief Detach a no-longer-needed interval from the active chain.
 * @param headPtr Receives the updated chain head.
 * @param remove Candidate to unlink from the active chain.
 * @return True when the interval was detached.
 */
bool GraphCoincidence::Release(CoincidentSpans** headPtr, CoincidentSpans* remove) {
    CoincidentSpans* coin = *headPtr;
    CoincidentSpans* prev = nullptr;
    CoincidentSpans* next;
    while (coin) {
        next = coin->Next();
        if (coin == remove) {
            if (prev) {
                prev->SetNext(next);
            } else {
                *headPtr = next;
            }
            break;
        }
        prev = coin;
        coin = next;
    }
    return coin != nullptr;
}

/**
 * @brief Return detached interval records to the reusable pool.
 * @param headPtr Receives the updated chain head.
 */
void GraphCoincidence::ReleaseDeleted(CoincidentSpans** headPtr) {
    CoincidentSpans* coin = *headPtr;
    CoincidentSpans* prev = nullptr;
    CoincidentSpans* next;
    while (coin) {
        next = coin->Next();
        if (coin->CoinPtTStart()->Deleted()) {
            if (prev) {
                prev->SetNext(next);
            } else {
                *headPtr = next;
            }
        } else {
            prev = coin;
        }
        coin = next;
    }
}

/**
 * @brief Return detached interval records to the reusable pool.
 */
void GraphCoincidence::ReleaseDeleted() {
    this->ReleaseDeleted(&head_);
    this->ReleaseDeleted(&top_);
}

/**
 * @brief Reestablish the first live interval after removal.
 */
void GraphCoincidence::RestoreHead() {
    CoincidentSpans** headPtr = &head_;
    while (*headPtr) {
        headPtr = (*headPtr)->NextPtr();
    }
    *headPtr = top_;
    top_     = nullptr;

    /*
     * segments may have collapsed in the meantime; remove empty referenced segments
     */
    headPtr = &head_;
    while (*headPtr) {
        CoincidentSpans* test = *headPtr;
        if (test->CoinPtTStart()->Segment()->Done() || test->OppPtTStart()->Segment()->Done()) {
            *headPtr = test->Next();
            continue;
        }
        headPtr = (*headPtr)->NextPtr();
    }
}

/*
 * Please keep this in sync with debugExpand()
 * expand the range by checking adjacent spans for coincidence
 */

/**
 * @brief Grow the overlap to include adjacent matching intervals.
 * @return True when the candidate interval can grow.
 */
bool GraphCoincidence::Expand() {
    CoincidentSpans* coin = head_;
    if (!coin) {
        return false;
    }
    bool expanded = false;
    do {
        if (coin->Expand()) {
            /*
             * check to see if multiple spans expanded so they are now identical
             */
            CoincidentSpans* test = head_;
            do {
                if (coin == test) {
                    continue;
                }
                if (coin->CoinPtTStart() == test->CoinPtTStart() &&
                    coin->OppPtTStart() == test->OppPtTStart()) {
                    this->Release(&head_, test);
                    break;
                }
            } while ((test = test->Next()));
            expanded = true;
        }
    } while ((coin = coin->Next()));
    return expanded;
}

/**
 * @brief Locate the overlaps.
 * @param overlaps Shared intervals requiring further processing.
 * @return True when the overlapping intervals could be classified.
 */
bool GraphCoincidence::FindOverlaps(GraphCoincidence* overlaps) const {
    overlaps->head_ = overlaps->top_ = nullptr;
    CoincidentSpans* outer           = head_;
    while (outer) {
        const GraphSegment* outerCoin = outer->CoinPtTStart()->Segment();
        const GraphSegment* outerOpp  = outer->OppPtTStart()->Segment();
        CoincidentSpans*    inner     = outer;
        while ((inner = inner->Next())) {
            const GraphSegment* innerCoin = inner->CoinPtTStart()->Segment();
            if (outerCoin == innerCoin) {
                /*
                 * both winners are the same segment, so there's no additional overlap
                 */
                continue;
            }
            const GraphSegment* innerOpp = inner->OppPtTStart()->Segment();
            const GraphPtT*     overlapS;
            const GraphPtT*     overlapE;
            if ((outerOpp == innerCoin && GraphPtT::Overlaps(
                                              outer->OppPtTStart(),
                                              outer->OppPtTEnd(),
                                              inner->CoinPtTStart(),
                                              inner->CoinPtTEnd(),
                                              &overlapS,
                                              &overlapE)) ||
                (outerCoin == innerOpp && GraphPtT::Overlaps(
                                              outer->CoinPtTStart(),
                                              outer->CoinPtTEnd(),
                                              inner->OppPtTStart(),
                                              inner->OppPtTEnd(),
                                              &overlapS,
                                              &overlapE)) ||
                (outerOpp == innerOpp && GraphPtT::Overlaps(
                                             outer->OppPtTStart(),
                                             outer->OppPtTEnd(),
                                             inner->OppPtTStart(),
                                             inner->OppPtTEnd(),
                                             &overlapS,
                                             &overlapE))) {
                if (!overlaps->AddOverlap(
                        outerCoin, outerOpp, innerCoin, innerOpp, overlapS, overlapE)) {
                    return false;
                }
            }
        }
        outer = outer->Next();
    }
    return true;
}

/**
 * @brief Repair references after combining adjacent split locations.
 * @param deleted Head of the detached interval chain.
 * @param kept Surviving location after the merge.
 */
void GraphCoincidence::FixUp(GraphPtT* deleted, const GraphPtT* kept) {
    if (head_) {
        this->FixUp(&head_, deleted, kept);
    }
    if (top_) {
        this->FixUp(&top_, deleted, kept);
    }
}

/**
 * @brief Repair references after combining adjacent split locations.
 * @param headPtr Receives the updated chain head.
 * @param deleted Head of the detached interval chain.
 * @param kept Surviving location after the merge.
 */
void GraphCoincidence::FixUp(CoincidentSpans** headPtr, GraphPtT* deleted, const GraphPtT* kept) {
    CoincidentSpans* coin = *headPtr;
    while (coin) {
        CoincidentSpans* next = coin->Next();
        if (coin->CoinPtTStart() == deleted) {
            if (coin->CoinPtTEnd()->Span() == kept->Span()) {
                this->Release(headPtr, coin);
                coin = next;
                continue;
            }
            coin->SetCoinPtTStart(kept);
        }
        if (coin->CoinPtTEnd() == deleted) {
            if (coin->CoinPtTStart()->Span() == kept->Span()) {
                this->Release(headPtr, coin);
                coin = next;
                continue;
            }
            coin->SetCoinPtTEnd(kept);
        }
        if (coin->OppPtTStart() == deleted) {
            if (coin->OppPtTEnd()->Span() == kept->Span()) {
                this->Release(headPtr, coin);
                coin = next;
                continue;
            }
            coin->SetOppPtTStart(kept);
        }
        if (coin->OppPtTEnd() == deleted) {
            if (coin->OppPtTStart()->Span() == kept->Span()) {
                this->Release(headPtr, coin);
                coin = next;
                continue;
            }
            coin->SetOppPtTEnd(kept);
        }
        coin = next;
    }
}

/*
 * Please keep this in sync with debugMark()
 */

/*
 * this sets up the coincidence links in the segments when the coincidence crosses multiple spans
 */

/**
 * @brief Record the current overlap in the associated span chain.
 * @return True when the shared interval could be marked.
 */
bool GraphCoincidence::Mark() {
    CoincidentSpans* coin = head_;
    if (!coin) {
        return true;
    }
    do {
        GraphSpanBase* startBase = coin->CoinPtTStartWritable()->Span();
        if (!startBase->UpCastable()) {
            return false;
        }
        GraphSpan* start = startBase->UpCast();
        if (start->Deleted()) {
            return false;
        }
        GraphSpanBase* end = coin->CoinPtTEndWritable()->Span();

        GraphSpanBase* oStart = coin->OppPtTStartWritable()->Span();

        GraphSpanBase* oEnd = coin->OppPtTEndWritable()->Span();
        if (oEnd->Deleted()) {
            return false;
        }
        bool flipped = coin->Flipped();
        if (flipped) {
            using std::swap;
            swap(oStart, oEnd);
        }

        /*
         * coin and opp spans may not match up. Mark the ends, and then let the interior
         *            get marked as many times as the spans allow
         */
        if (!oStart->UpCastable()) {
            return false;
        }
        start->InsertCoincidence(oStart->UpCast());
        end->InsertCoinEnd(oEnd);
        const GraphSegment* segment  = start->Segment();
        const GraphSegment* oSegment = oStart->Segment();
        GraphSpanBase*      next     = start;
        GraphSpanBase*      oNext    = oStart;
        bool                ordered;
        if (!coin->Ordered(&ordered)) {
            return false;
        }
        while ((next = next->UpCast()->Next()) != end) {
            if (!next->UpCastable()) {
                return false;
            }
            if (!next->UpCast()->InsertCoincidence(oSegment, flipped, ordered)) {
                return false;
            }
        }
        while ((oNext = oNext->UpCast()->Next()) != oEnd) {
            if (!oNext->UpCastable()) {
                return false;
            }
            if (!oNext->UpCast()->InsertCoincidence(segment, flipped, ordered)) {
                return false;
            }
        }
    } while ((coin = coin->Next()));
    return true;
}

/*
 * Please keep in sync with debugMarkCheckCollapse()
 */

/**
 * @brief Schedule an overlap for a collapse check.
 * @param headPtr Receives the updated chain head.
 * @param test Candidate to compare with the current geometry.
 */
void GraphCoincidence::MarkCheckCollapse(CoincidentSpans** headPtr, GraphPtT* test) {
    CoincidentSpans* coin = *headPtr;
    while (coin) {
        CoincidentSpans* next = coin->Next();
        if (coin->CheckCollapse(test)) {
            if (ZeroOrOne(coin->CoinPtTStart()->t_) && ZeroOrOne(coin->CoinPtTEnd()->t_)) {
                coin->CoinPtTStartWritable()->Segment()->MarkAllDone();
            }
            if (ZeroOrOne(coin->OppPtTStart()->t_) && ZeroOrOne(coin->OppPtTEnd()->t_)) {
                coin->OppPtTStartWritable()->Segment()->MarkAllDone();
            }
            this->Release(headPtr, coin);
        }
        coin = next;
    }
}

/*
 * Please keep in sync with debugMarkCheckCollapse()
 */

/**
 * @brief Schedule an overlap for a collapse check.
 * @param test Candidate to compare with the current geometry.
 */
void GraphCoincidence::MarkCheckCollapse(GraphPtT* test) {
    MarkCheckCollapse(&head_, test);
    MarkCheckCollapse(&top_, test);
}

/**
 * @brief Test whether both control rays bound the full sweep.
 * @param coinSeg Primary segment of the shared run.
 * @param oppSeg Other segment of the shared run.
 * @return True when both control rays enclose the curve.
 */
bool GraphCoincidence::Ordered(const GraphSegment* coinSeg, const GraphSegment* oppSeg) {
    if (coinSeg->Verb() < oppSeg->Verb()) {
        return true;
    }
    if (coinSeg->Verb() > oppSeg->Verb()) {
        return false;
    }
    int           count = (GraphVerbToPoints(coinSeg->Verb()) + 1) * 2;
    const Scalar* cPt   = &coinSeg->Pts()[0].x_;
    const Scalar* oPt   = &oppSeg->Pts()[0].x_;
    for (int index = 0; index < count; ++index) {
        if (*cPt < *oPt) {
            return true;
        }
        if (*cPt > *oPt) {
            return false;
        }
        ++cPt;
        ++oPt;
    }
    return true;
}

/**
 * @brief Calculate the interval shared by both parameter ranges.
 * @param coin1s Start vertex of the first shared interval.
 * @param coin1e End vertex of the first shared interval.
 * @param coin2s Start vertex of the second shared interval.
 * @param coin2e End vertex of the second shared interval.
 * @param overS Start of the common interval.
 * @param overE End of the common interval.
 * @return True when a shared interval was found.
 */
bool GraphCoincidence::Overlap(
    const GraphPtT* coin1s,
    const GraphPtT* coin1e,
    const GraphPtT* coin2s,
    const GraphPtT* coin2e,
    double*         overS,
    double*         overE) const {
    *overS = std::max(std::min(coin1s->t_, coin1e->t_), std::min(coin2s->t_, coin2e->t_));
    *overE = std::min(std::max(coin1s->t_, coin1e->t_), std::max(coin2s->t_, coin2e->t_));
    return *overS < *overE;
}

/**
 * @brief Detach a no-longer-needed interval from the active chain.
 * @param deleted Head of the detached interval chain.
 */
void GraphCoincidence::Release(const GraphSegment* deleted) {
    CoincidentSpans* coin = head_;
    while (coin) {
        CoincidentSpans* next = coin->Next();
        if (coin->CoinPtTStart()->Segment() == deleted ||
            coin->CoinPtTEnd()->Segment() == deleted || coin->OppPtTStart()->Segment() == deleted ||
            coin->OppPtTEnd()->Segment() == deleted) {
            this->Release(&head_, coin);
        }
        coin = next;
    }
}

}
