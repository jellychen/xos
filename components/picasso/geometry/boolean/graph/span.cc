/**
 * @file span.cc
 * @brief Split locations, vertex rings and propagation of winding counts.
 */

/*
 * Copyright 2014 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "span.h"
#include "../curve/arithmetic.h"
#include "../storage.h"
#include "coincidence.h"
#include "contour.h"
#include "segment.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Identify a second representation of the same split parameter.
 * @return True when two distinct links refer to the same parameter.
 */
bool GraphPtT::Alias() const {
    return this->Span()->PtT() != this;
}

/**
 * @brief Check whether the current interval contributes to the selected boundary.
 * @return Borrowed graph point parameter within the current operation.
 */
const GraphPtT* GraphPtT::Active() const {
    if (!deleted_) {
        return this;
    }
    const GraphPtT* ptT     = this;
    const GraphPtT* stopPtT = ptT;
    while ((ptT = ptT->Next()) != stopPtT) {
        if (ptT->span_ == span_ && !ptT->deleted_) {
            return ptT;
        }
    }

    /*
     * should never return deleted; caller must abort
     */
    return nullptr;
}

/**
 * @brief Check whether the candidate is inside the represented range.
 * @param check Candidate vertex to locate in the incidence ring.
 * @return True when the supplied value lies in the represented range.
 */
bool GraphPtT::Contains(const GraphPtT* check) const {
    const GraphPtT* ptT     = this;
    const GraphPtT* stopPtT = ptT;
    while ((ptT = ptT->Next()) != stopPtT) {
        if (ptT == check) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Check whether the candidate is inside the represented range.
 * @param segment Source edge containing the interval.
 * @param pt Candidate position in path coordinates.
 * @return True when the supplied value lies in the represented range.
 */
bool GraphPtT::Contains(const GraphSegment* segment, const FloatPoint& pt) const {
    const GraphPtT* ptT     = this;
    const GraphPtT* stopPtT = ptT;
    while ((ptT = ptT->Next()) != stopPtT) {
        if (ptT->pt_ == pt && ptT->Segment() == segment) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Check whether the candidate is inside the represented range.
 * @param segment Source edge containing the interval.
 * @param t Normalized curve parameter.
 * @return True when the supplied value lies in the represented range.
 */
bool GraphPtT::Contains(const GraphSegment* segment, double t) const {
    const GraphPtT* ptT     = this;
    const GraphPtT* stopPtT = ptT;
    while ((ptT = ptT->Next()) != stopPtT) {
        if (ptT->t_ == t && ptT->Segment() == segment) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Check whether the candidate is inside the represented range.
 * @param check Candidate vertex to locate in the incidence ring.
 * @return Borrowed graph point parameter within the current operation.
 */
const GraphPtT* GraphPtT::Contains(const GraphSegment* check) const {
    const GraphPtT* ptT     = this;
    const GraphPtT* stopPtT = ptT;
    while ((ptT = ptT->Next()) != stopPtT) {
        if (ptT->Segment() == check && !ptT->Deleted()) {
            return ptT;
        }
    }
    return nullptr;
}

/**
 * @brief Read the owning contour.
 * @return Borrowed owning contour within this operation.
 */
GraphContour* GraphPtT::Contour() const {
    return Segment()->Contour();
}

/**
 * @brief Search for a matching entry among live candidates.
 * @param segment Source edge containing the interval.
 * @return Borrowed graph point parameter within the current operation.
 */
const GraphPtT* GraphPtT::Find(const GraphSegment* segment) const {
    const GraphPtT* ptT     = this;
    const GraphPtT* stopPtT = ptT;
    do {
        if (ptT->Segment() == segment && !ptT->Deleted()) {
            return ptT;
        }
        ptT = ptT->next_;
    } while (stopPtT != ptT);
    return nullptr;
}

/**
 * @brief Read the shared state of this operation.
 * @return Borrowed shared state of this operation within this operation.
 */
GraphGlobalState* GraphPtT::GlobalState() const {
    return Contour()->GlobalState();
}

/**
 * @brief Initialize the state required before the first traversal.
 * @param span Split interval under consideration.
 * @param t Normalized curve parameter.
 * @param pt Candidate position in path coordinates.
 * @param duplicate Whether this position already occurs in the vertex ring.
 */
void GraphPtT::Init(GraphSpanBase* span, double t, const FloatPoint& pt, bool duplicate) {
    t_            = t;
    pt_           = pt;
    span_         = span;
    next_         = this;
    duplicate_pt_ = duplicate;
    deleted_      = false;
    coincident_   = false;
}

/**
 * @brief Test whether the parameter identifies an endpoint.
 * @return True when the parameter corresponds to an endpoint.
 */
bool GraphPtT::OnEnd() const {
    const GraphSpanBase* span = this->Span();
    if (span->PtT() != this) {
        return false;
    }
    const GraphSegment* segment = this->Segment();
    return span == segment->Head() || span == segment->Tail();
}

/**
 * @brief Check whether another incidence represents the same coordinate.
 * @param check Candidate vertex to locate in the incidence ring.
 * @return True when a matching position occurs earlier in the ring.
 */
bool GraphPtT::PtAlreadySeen(const GraphPtT* check) const {
    while (this != check) {
        if (this->pt_ == check->pt_) {
            return true;
        }
        check = check->next_;
    }
    return false;
}

/**
 * @brief Read the previous link in traversal order.
 * @return Borrowed previous link in traversal order within this operation.
 */
GraphPtT* GraphPtT::Prev() {
    GraphPtT* result = this;
    GraphPtT* next   = this;
    while ((next = next->next_) != this) {
        result = next;
    }

    return result;
}

/**
 * @brief Read the source edge.
 * @return Borrowed source edge within this operation.
 */
const GraphSegment* GraphPtT::Segment() const {
    return Span()->Segment();
}

/**
 * @brief Read the source edge.
 * @return Borrowed source edge within this operation.
 */
GraphSegment* GraphPtT::Segment() {
    return Span()->Segment();
}

/**
 * @brief Mark the vertex as detached from the live ring.
 */
void GraphPtT::SetDeleted() {
    deleted_ = true;
}

/**
 * @brief Link the corresponding split location on the opposite segment.
 * @param opp Corresponding geometry on the other side of the contact.
 * @return True when the two incident locations were connected.
 */
bool GraphSpanBase::AddOpp(GraphSpanBase* opp) {
    GraphPtT* oppPrev = this->PtT()->OppPrev(opp->PtT());
    if (!oppPrev) {
        return true;
    }
    if (!this->MergeMatches(opp)) {
        return false;
    }
    this->PtT()->AddOpp(opp->PtT(), oppPrev);
    this->CheckForCollapsedCoincidence();
    return true;
}

/**
 * @brief Detect a fragment whose controls have coalesced.
 * @param s First scalar operand.
 * @param e Second scalar operand.
 * @return Collapse status, including an error for an inconsistent interval.
 */
GraphSpanBase::Collapsed GraphSpanBase::CheckCollapse(double s, double e) const {
    const GraphPtT*     start     = &pt_t_;
    const GraphPtT*     startNext = nullptr;
    const GraphPtT*     walk      = start;
    double              min       = walk->t_;
    double              max       = min;
    const GraphSegment* segment   = this->Segment();
    int                 safetyNet = 100000;
    while ((walk = walk->Next()) != start) {
        if (!--safetyNet) {
            return Collapsed::STATE_ERROR;
        }
        if (walk == startNext) {
            return Collapsed::STATE_ERROR;
        }
        if (walk->Segment() != segment) {
            continue;
        }
        min = std::min(min, walk->t_);
        max = std::max(max, walk->t_);
        if (Between(min, s, max) && Between(min, e, max)) {
            return Collapsed::STATE_YES;
        }
        startNext = start->Next();
    }
    return Collapsed::STATE_NO;
}

/**
 * @brief Check whether the candidate is inside the represented range.
 * @param span Split interval under consideration.
 * @return True when the supplied value lies in the represented range.
 */
bool GraphSpanBase::Contains(const GraphSpanBase* span) const {
    const GraphPtT* start = &pt_t_;
    const GraphPtT* check = &span->pt_t_;

    const GraphPtT* walk = start;
    while ((walk = walk->Next()) != start) {
        if (walk == check) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Check whether the candidate is inside the represented range.
 * @param segment Source edge containing the interval.
 * @return Borrowed graph point parameter within the current operation.
 */
const GraphPtT* GraphSpanBase::Contains(const GraphSegment* segment) const {
    const GraphPtT* start = &pt_t_;
    const GraphPtT* walk  = start;
    while ((walk = walk->Next()) != start) {
        if (walk->Deleted()) {
            continue;
        }
        if (walk->Segment() == segment && walk->Span()->PtT() == walk) {
            return walk;
        }
    }
    return nullptr;
}

/**
 * @brief Search the shared endpoint ring for a matching split.
 * @param segment Source edge containing the interval.
 * @return True when the requested vertex occurs in the endpoint ring.
 */
bool GraphSpanBase::ContainsCoinEnd(const GraphSegment* segment) const {
    const GraphSpanBase* next = this;
    while ((next = next->coin_end_) != this) {
        if (next->Segment() == segment) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Read the owning contour.
 * @return Borrowed owning contour within this operation.
 */
GraphContour* GraphSpanBase::Contour() const {
    return Segment()->Contour();
}

/**
 * @brief Read the shared state of this operation.
 * @return Borrowed shared state of this operation within this operation.
 */
GraphGlobalState* GraphSpanBase::GlobalState() const {
    return Contour()->GlobalState();
}

/**
 * @brief Initialize the shared split location and its source parameter.
 * @param segment Source edge containing the interval.
 * @param prev Predecessor in traversal order.
 * @param t Normalized curve parameter.
 * @param pt Candidate position in path coordinates.
 */
void GraphSpanBase::InitBase(
    GraphSegment*     segment,
    GraphSpan*        prev,
    double            t,
    const FloatPoint& pt) {
    segment_ = segment;
    pt_t_.Init(this, t, pt, false);
    coin_end_   = this;
    from_angle_ = nullptr;
    prev_       = prev;
    span_adds_  = 0;
    aligned_    = true;
    chased_     = false;
}

/*
 * this pair of spans share a common t value or point; merge them and eliminate duplicates
 * this does not compute the best t or pt value; this merely moves all data into a single list
 */

/**
 * @brief Combine compatible entries while preserving their incident links.
 * @param span Split interval under consideration.
 */
void GraphSpanBase::Merge(GraphSpan* span) {
    GraphPtT* spanPtT = span->PtT();

    span->Release(this->PtT());
    if (this->Contains(span)) {
        /*
         * merge is already in the ptT loop
         */
        return;
    }
    GraphPtT* remainder = spanPtT->Next();
    this->PtT()->Insert(spanPtT);
    while (remainder != spanPtT) {
        GraphPtT* next    = remainder->Next();
        GraphPtT* compare = spanPtT->Next();
        while (compare != spanPtT) {
            GraphPtT* nextC = compare->Next();
            if (nextC->Span() == remainder->Span() && nextC->t_ == remainder->t_) {
                goto tryNextRemainder;
            }
            compare = nextC;
        }
        spanPtT->Insert(remainder);
    tryNextRemainder:
        remainder = next;
    }
    span_adds_ += span->span_adds_;
}

/*
 * please keep in sync with debugCheckForCollapsedCoincidence()
 */

/**
 * @brief Detect overlaps shortened to a single point by alignment.
 */
void GraphSpanBase::CheckForCollapsedCoincidence() {
    GraphCoincidence* coins = this->GlobalState()->Coincidence();
    if (coins->IsEmpty()) {
        return;
    }

    /*
     * the insert above may have put both ends of a coincident run in the same span
     * for each coincident ptT in loop; see if its opposite in is also in the loop
     * this implementation is the motivation for marking that a ptT is referenced by a coincident
     * span
     */
    GraphPtT* head = this->PtT();
    GraphPtT* test = head;
    do {
        if (!test->Coincident()) {
            continue;
        }
        coins->MarkCheckCollapse(test);
    } while ((test = test->Next()) != head);
    coins->ReleaseDeleted();
}

/*
 * please keep in sync with debugMergeMatches()
 * Look to see if pt-t linked list contains same segment more than once
 * if so, and if each pt-t is directly pointed to by spans in that segment,
 * merge them
 * keep the points, but remove spans so that the segment doesn't have 2 or more
 * spans pointing to the same pt-t loop at different loop elements
 */

/**
 * @brief Reconcile matching split locations around a vertex.
 * @param opp Corresponding geometry on the other side of the contact.
 * @return True when matching entries could be reconciled.
 */
bool GraphSpanBase::MergeMatches(GraphSpanBase* opp) {
    GraphPtT*       test = &pt_t_;
    GraphPtT*       testNext;
    const GraphPtT* stop        = test;
    int             safetyHatch = 1000000;
    do {
        if (!--safetyHatch) {
            return false;
        }
        testNext = test->Next();
        if (test->Deleted()) {
            continue;
        }
        GraphSpanBase* testBase = test->Span();

        GraphSegment* segment = test->Segment();
        if (segment->Done()) {
            continue;
        }
        GraphPtT*       inner     = opp->PtT();
        const GraphPtT* innerStop = inner;
        do {
            if (inner->Segment() != segment) {
                continue;
            }
            if (inner->Deleted()) {
                continue;
            }
            GraphSpanBase* innerBase = inner->Span();

            /*
             * when the intersection is first detected, the span base is marked if there are
             * more than one point in the intersection.
             */
            if (!ZeroOrOne(inner->t_)) {
                innerBase->UpCast()->Release(test);
            } else {
                if (!ZeroOrOne(test->t_)) {
                    testBase->UpCast()->Release(inner);
                } else {
                    /*
                     * mark segment as collapsed
                     */
                    segment->MarkAllDone();

                    test->SetDeleted();

                    inner->SetDeleted();
                }
            }
            break;
        } while ((inner = inner->Next()) != innerStop);
    } while ((test = testNext) != stop);
    this->CheckForCollapsedCoincidence();
    return true;
}

/**
 * @brief Accumulate signed contributions on the selected side.
 * @return Accumulated winding count across the incident angles.
 */
int GraphSpan::ComputeWindSum() {
    GraphGlobalState* globals     = this->GlobalState();
    GraphContour*     contourHead = globals->ContourHead();
    int               windTry     = 0;
    while (!this->SortableTop(contourHead) && ++windTry < GraphGlobalState::MAX_WINDING_TRIES) {
    }
    return this->WindSum();
}

/**
 * @brief Look for the requested shared portion in the overlap registry.
 * @param segment Source edge containing the interval.
 * @return True when the current records include the requested overlap.
 */
bool GraphSpan::ContainsCoincidence(const GraphSegment* segment) const {
    const GraphSpan* next = coincident_;
    do {
        if (next->Segment() == segment) {
            return true;
        }
    } while ((next = next->coincident_) != this);
    return false;
}

/**
 * @brief Initialize the state required before the first traversal.
 * @param segment Source edge containing the interval.
 * @param prev Predecessor in traversal order.
 * @param t Normalized curve parameter.
 * @param pt Candidate position in path coordinates.
 */
void GraphSpan::Init(GraphSegment* segment, GraphSpan* prev, double t, const FloatPoint& pt) {
    InitBase(segment, prev, t, pt);
    coincident_ = this;
    to_angle_   = nullptr;
    wind_sum_ = opp_sum_ = kMinS32;
    wind_value_          = 1;
    opp_value_           = 0;
    top_t_try_           = 0;
    chased_ = done_ = false;
    segment->BumpCount();
    already_added_ = false;
}

/*
 * Please keep this in sync with debugInsertCoincidence()
 */

/**
 * @brief Insert the registry of overlapping intervals.
 * @param segment Source edge containing the interval.
 * @param flipped Whether the axis-aligned segment runs in reverse.
 * @param ordered Whether both control rays enclose the curve.
 * @return True when the overlap was linked to both segments.
 */
bool GraphSpan::InsertCoincidence(const GraphSegment* segment, bool flipped, bool ordered) {
    if (this->ContainsCoincidence(segment)) {
        return true;
    }
    GraphPtT* next = &pt_t_;
    while ((next = next->Next()) != &pt_t_) {
        if (next->Segment() == segment) {
            GraphSpan*     span;
            GraphSpanBase* base = next->Span();
            if (!ordered) {
                const GraphPtT* spanEndPtT = next_->Contains(segment);
                if (!spanEndPtT) {
                    return false;
                }
                const GraphSpanBase* spanEnd = spanEndPtT->Span();
                const GraphPtT*      start   = base->PtT()->Starter(spanEnd->PtT());
                if (!start->Span()->UpCastable()) {
                    return false;
                }
                span = const_cast<GraphSpan*>(start->Span()->UpCast());
            } else if (flipped) {
                span = base->Prev();
                if (!span) {
                    return false;
                }
            } else {
                if (!base->UpCastable()) {
                    return false;
                }
                span = base->UpCast();
            }
            this->InsertCoincidence(span);
            return true;
        }
    }
    return true;
}

/**
 * @brief Detach a no-longer-needed interval from the active chain.
 * @param kept Surviving location after the merge.
 */
void GraphSpan::Release(const GraphPtT* kept) {
    GraphSpan* prev = this->Prev();

    GraphSpanBase* next = this->Next();

    prev->SetNext(next);
    next->SetPrev(prev);
    this->Segment()->Release(this);
    GraphCoincidence* coincidence = this->GlobalState()->Coincidence();
    if (coincidence) {
        coincidence->FixUp(this->PtT(), kept);
    }
    this->PtT()->SetDeleted();
    GraphPtT*            stopPtT  = this->PtT();
    GraphPtT*            testPtT  = stopPtT;
    const GraphSpanBase* keptSpan = kept->Span();
    do {
        if (this == testPtT->Span()) {
            testPtT->SetSpan(keptSpan);
        }
    } while ((testPtT = testPtT->Next()) != stopPtT);
}

/**
 * @brief Record the accumulated count of the other operand.
 * @param oppSum Accumulated crossing count for the opposite operand.
 */
void GraphSpan::SetOppSum(int oppSum) {
    if (opp_sum_ != kMinS32 && opp_sum_ != oppSum) {
        this->GlobalState()->SetWindingFailed();
        return;
    }

    opp_sum_ = oppSum;
}

/**
 * @brief Record the accumulated signed crossing count.
 * @param windSum Signed count on the classified face.
 */
void GraphSpan::SetWindSum(int windSum) {
    if (wind_sum_ != kMinS32 && wind_sum_ != windSum) {
        this->GlobalState()->SetWindingFailed();
        return;
    }

    wind_sum_ = windSum;
}

}
