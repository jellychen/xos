/**
 * @file segment.cc
 * @brief Split locations, directed intervals and winding along one source edge.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "segment.h"
#include "../curve/line.h"
#include "../intersection/intersections.h"
#include "../storage.h"
#include "coincidence.h"
#include "contour.h"
#include "path-writer.h"

namespace XOS::Picasso::Detail::Boolean {

/*
 * After computing raw intersections, post process all segments to:
 * - find small collections of points that can be collapsed to a single point
 * - find missing intersections to resolve differences caused by different algorithms
 *
 * Consider segments containing tiny or small intervals. Consider coincident segments
 * because coincidence finds intersections through distance measurement that non-coincident
 * intersection tests cannot.
 */
static constexpr bool kUnaryActiveEdge[2][2] = {

    /*
     * from=0  from=1
     * to=0,1  to=0,1
     */
    {(false),  (true)},
    { (true), (false)},
};
static constexpr bool kActiveEdge[XOR_OP + 1][2][2][2][2] = {

    /*
     * miFrom=0                              miFrom=1
     * miTo=0             miTo=1             miTo=0             miTo=1
     * suFrom=0    1      suFrom=0    1      suFrom=0    1      suFrom=0    1
     * suTo=0,1 suTo=0,1  suTo=0,1 suTo=0,1  suTo=0,1 suTo=0,1  suTo=0,1 suTo=0,1
     */
    {{{{(false), (false)}, {(false), (false)}}, {{(true), (false)}, {(true), (false)}}},
     {{{(true), (true)}, {(false), (false)}}, {{(false), (true)}, {(true), (false)}}}  },
    {{{{(false), (false)}, {(false), (false)}}, {{(false), (true)}, {(false), (true)}}},
     {{{(false), (false)}, {(true), (true)}}, {{(false), (true)}, {(true), (false)}}}  },
    {  {{{(false), (true)}, {(true), (false)}}, {{(true), (true)}, {(false), (false)}}},
     {{{(true), (false)}, {(true), (false)}}, {{(false), (false)}, {(false), (false)}}}},
    {  {{{(false), (true)}, {(true), (false)}}, {{(true), (false)}, {(false), (true)}}},
     {{{(true), (false)}, {(false), (true)}}, {{(false), (true)}, {(true), (false)}}}  },
};

/**
 * @brief Locate an outgoing edge that separates selected and unselected faces.
 * @param start Start of the directed interval.
 * @param startPtr Start location updated as traversal advances.
 * @param endPtr End location updated as traversal advances.
 * @param done Indicates that traversal of this branch has completed.
 * @return Borrowed graph angle within the current operation.
 */
GraphAngle* GraphSegment::ActiveAngle(
    GraphSpanBase*  start,
    GraphSpanBase** startPtr,
    GraphSpanBase** endPtr,
    bool*           done) {
    if (GraphAngle* result = ActiveAngleInner(start, startPtr, endPtr, done)) {
        return result;
    }
    if (GraphAngle* result = ActiveAngleOther(start, startPtr, endPtr, done)) {
        return result;
    }
    return nullptr;
}

/**
 * @brief Inspect the inner face while chasing an active direction.
 * @param start Start of the directed interval.
 * @param startPtr Start location updated as traversal advances.
 * @param endPtr End location updated as traversal advances.
 * @param done Indicates that traversal of this branch has completed.
 * @return Borrowed graph angle within the current operation.
 */
GraphAngle* GraphSegment::ActiveAngleInner(
    GraphSpanBase*  start,
    GraphSpanBase** startPtr,
    GraphSpanBase** endPtr,
    bool*           done) {
    GraphSpan* upSpan = start->UpCastable();
    if (upSpan) {
        if (upSpan->WindValue() || upSpan->OppValue()) {
            GraphSpanBase* next = upSpan->Next();
            if (!*endPtr) {
                *startPtr = start;
                *endPtr   = next;
            }
            if (!upSpan->Done()) {
                if (upSpan->WindSum() != kMinS32) {
                    return SpanToAngle(start, next);
                }
                *done = false;
            }
        } else {
        }
    }
    GraphSpan* downSpan = start->Prev();

    /*
     * edge leading into junction
     */
    if (downSpan) {
        if (downSpan->WindValue() || downSpan->OppValue()) {
            if (!*endPtr) {
                *startPtr = start;
                *endPtr   = downSpan;
            }
            if (!downSpan->Done()) {
                if (downSpan->WindSum() != kMinS32) {
                    return SpanToAngle(start, downSpan);
                }
                *done = false;
            }
        } else {
        }
    }
    return nullptr;
}

/**
 * @brief Search the other incidences at the current vertex.
 * @param start Start of the directed interval.
 * @param startPtr Start location updated as traversal advances.
 * @param endPtr End location updated as traversal advances.
 * @param done Indicates that traversal of this branch has completed.
 * @return Borrowed graph angle within the current operation.
 */
GraphAngle* GraphSegment::ActiveAngleOther(
    GraphSpanBase*  start,
    GraphSpanBase** startPtr,
    GraphSpanBase** endPtr,
    bool*           done) {
    GraphPtT*      oPtT  = start->PtT()->Next();
    GraphSegment*  other = oPtT->Segment();
    GraphSpanBase* oSpan = oPtT->Span();
    return other->ActiveAngleInner(oSpan, startPtr, endPtr, done);
}

/**
 * @brief Determine whether crossing the span changes the binary fill result.
 * @param start Start of the directed interval.
 * @param end End of the directed interval.
 * @param xorMiMask Fill mask for the minuend.
 * @param xorSuMask Fill mask for the subtrahend.
 * @param op Set predicate applied to the two interior states.
 * @return True when the set predicate differs on the two sides of the edge.
 */
bool GraphSegment::ActiveOp(
    GraphSpanBase* start,
    GraphSpanBase* end,
    int            xorMiMask,
    int            xorSuMask,
    ContourPathOp  op) {
    int sumMiWinding = this->UpdateWinding(end, start);
    int sumSuWinding = this->UpdateOppWinding(end, start);
    if (this->Operand()) {
        using std::swap;
        swap(sumMiWinding, sumSuWinding);
    }
    return this->ActiveOp(xorMiMask, xorSuMask, start, end, op, &sumMiWinding, &sumSuWinding);
}

/**
 * @brief Determine whether crossing the span changes the binary fill result.
 * @param xorMiMask Fill mask for the minuend.
 * @param xorSuMask Fill mask for the subtrahend.
 * @param start Start of the directed interval.
 * @param end End of the directed interval.
 * @param op Set predicate applied to the two interior states.
 * @param sumMiWinding Running signed count for the minuend.
 * @param sumSuWinding Running signed count for the subtrahend.
 * @return True when the set predicate differs on the two sides of the edge.
 */
bool GraphSegment::ActiveOp(
    int            xorMiMask,
    int            xorSuMask,
    GraphSpanBase* start,
    GraphSpanBase* end,
    ContourPathOp  op,
    int*           sumMiWinding,
    int*           sumSuWinding) {
    int maxWinding, sumWinding, oppMaxWinding, oppSumWinding;
    this->SetUpWindings(
        start,
        end,
        sumMiWinding,
        sumSuWinding,
        &maxWinding,
        &sumWinding,
        &oppMaxWinding,
        &oppSumWinding);
    bool miFrom;
    bool miTo;
    bool suFrom;
    bool suTo;
    if (Operand()) {
        miFrom = (oppMaxWinding & xorMiMask) != 0;
        miTo   = (oppSumWinding & xorMiMask) != 0;
        suFrom = (maxWinding & xorSuMask) != 0;
        suTo   = (sumWinding & xorSuMask) != 0;
    } else {
        miFrom = (maxWinding & xorMiMask) != 0;
        miTo   = (sumWinding & xorMiMask) != 0;
        suFrom = (oppMaxWinding & xorSuMask) != 0;
        suTo   = (oppSumWinding & xorSuMask) != 0;
    }
    bool result = kActiveEdge[op][miFrom][miTo][suFrom][suTo];
    return result;
}

/**
 * @brief Determine whether crossing the span enters or leaves the filled region.
 * @param start Start of the directed interval.
 * @param end End of the directed interval.
 * @return True when crossing the edge changes interior membership.
 */
bool GraphSegment::ActiveWinding(GraphSpanBase* start, GraphSpanBase* end) {
    int sumWinding = UpdateWinding(end, start);
    return ActiveWinding(start, end, &sumWinding);
}

/**
 * @brief Determine whether crossing the span enters or leaves the filled region.
 * @param start Start of the directed interval.
 * @param end End of the directed interval.
 * @param sumWinding Running signed count for this operand.
 * @return True when crossing the edge changes interior membership.
 */
bool GraphSegment::ActiveWinding(GraphSpanBase* start, GraphSpanBase* end, int* sumWinding) {
    int maxWinding;
    SetUpWinding(start, end, &maxWinding, sumWinding);
    bool from   = maxWinding != 0;
    bool to     = *sumWinding != 0;
    bool result = kUnaryActiveEdge[from][to];
    return result;
}

/**
 * @brief Emit the oriented portion between two split locations.
 * @param start Start of the directed interval.
 * @param end End of the directed interval.
 * @param path Source contour stream.
 * @return False if the selected boundary cannot be reconstructed.
 */
bool GraphSegment::AddCurveTo(
    const GraphSpanBase* start,
    const GraphSpanBase* end,
    ContourPathWriter*   path) const {
    const GraphSpan* spanStart = start->Starter(end);
    if (spanStart->AlreadyAdded()) {
        return false;
    }
    const_cast<GraphSpan*>(spanStart)->MarkAdded();
    DCurveSweep curvePart;
    start->Segment()->SubDivide(start, end, &curvePart.curve_);
    curvePart.SetCurveHullSweep(verb_);
    ContourPath::Verb verb = curvePart.IsCurve() ? verb_ : ContourPath::LINE_VERB;
    path->DeferredMove(start->PtT());
    switch (verb) {
    case ContourPath::LINE_VERB:
        if (!path->DeferredLine(end->PtT())) {
            return false;
        }
        break;
    case ContourPath::QUAD_VERB:
        path->QuadTo(curvePart.curve_.quad_[1].AsFloatPoint(), end->PtT());
        break;
    case ContourPath::CONIC_VERB:
        path->ConicTo(
            curvePart.curve_.conic_[1].AsFloatPoint(), end->PtT(), curvePart.curve_.conic_.weight_);
        break;
    case ContourPath::CUBIC_VERB:
        path->CubicTo(
            curvePart.curve_.cubic_[1].AsFloatPoint(),
            curvePart.curve_.cubic_[2].AsFloatPoint(),
            end->PtT());
        break;
    default: break;
    }
    return true;
}

/**
 * @brief Look up a previously created split at the candidate position.
 * @param t Normalized curve parameter.
 * @param opp Corresponding geometry on the other side of the contact.
 * @return Borrowed graph point parameter within the current operation.
 */
const GraphPtT* GraphSegment::Existing(double t, const GraphSegment* opp) const {
    const GraphSpanBase* test = &head_;
    const GraphPtT*      testPtT;
    FloatPoint           pt = this->PtAtT(t);
    do {
        testPtT = test->PtT();
        if (testPtT->t_ == t) {
            break;
        }
        if (!this->Match(testPtT, this, t, pt)) {
            if (t < testPtT->t_) {
                return nullptr;
            }
            continue;
        }
        if (!opp) {
            return testPtT;
        }
        const GraphPtT* loop = testPtT->Next();
        while (loop != testPtT) {
            if (loop->Segment() == this && loop->t_ == t && loop->pt_ == pt) {
                goto foundMatch;
            }
            loop = loop->Next();
        }
        return nullptr;
    } while ((test = test->UpCast()->Next()));
foundMatch:
    return opp && !test->Contains(opp) ? nullptr : testPtT;
}

/*
 * break the span so that the coincident part does not change the angle of the remainder
 */

/**
 * @brief Extend the registry with an enlarged shared interval.
 * @param newT Parameter of the proposed split location.
 * @param test Candidate to compare with the current geometry.
 * @param startOver Whether to restart the current search.
 * @return True when the extended overlap was accepted.
 */
bool GraphSegment::AddExpanded(double newT, const GraphSpanBase* test, bool* startOver) {
    if (this->Contains(newT)) {
        return true;
    }
    this->GlobalState()->ResetAllocatedOpSpan();
    if (!Between(0, newT, 1)) {
        return false;
    }
    GraphPtT* newPtT = this->AddT(newT);
    *startOver |= this->GlobalState()->AllocatedOpSpan();
    if (!newPtT) {
        return false;
    }
    newPtT->pt_       = this->PtAtT(newT);
    GraphPtT* oppPrev = test->PtT()->OppPrev(newPtT);
    if (oppPrev) {
        /*
         * const cast away to change linked list; pt/t values stays unchanged
         */
        GraphSpanBase* writableTest = const_cast<GraphSpanBase*>(test);
        writableTest->MergeMatches(newPtT->Span());
        writableTest->PtT()->AddOpp(newPtT, oppPrev);
        writableTest->CheckForCollapsedCoincidence();
    }
    return true;
}

/*
 * Please keep this in sync with debugAddT()
 */

/**
 * @brief Insert or reuse a split location on the source edge.
 * @param t Normalized curve parameter.
 * @param pt Candidate position in path coordinates.
 * @return Borrowed graph point parameter within the current operation.
 */
GraphPtT* GraphSegment::AddT(double t, const FloatPoint& pt) {
    GraphSpanBase* spanBase = &head_;
    do {
        GraphPtT* result = spanBase->PtT();
        if (t == result->t_ || (!ZeroOrOne(t) && this->Match(result, this, t, pt))) {
            spanBase->BumpSpanAdds();
            return result;
        }
        if (t < result->t_) {
            GraphSpan* prev = result->Span()->Prev();
            if (!prev) {
                return nullptr;
            }

            /*
             * marks in global state that new op span has been allocated
             */
            GraphSpan* span = this->Insert(prev);
            span->Init(this, prev, t, pt);
            span->BumpSpanAdds();
            return span->PtT();
        }
        if (spanBase == &tail_) {
            return nullptr;
        }
    } while ((spanBase = spanBase->UpCast()->Next()));

    /*
     * we never get here, but need this to satisfy compiler
     */
    return nullptr;
}

/**
 * @brief Insert or reuse a split location on the source edge.
 * @param t Normalized curve parameter.
 * @return Borrowed graph point parameter within the current operation.
 */
GraphPtT* GraphSegment::AddT(double t) {
    return AddT(t, this->PtAtT(t));
}

/**
 * @brief Construct both directed incidences for each surviving span.
 */
void GraphSegment::CalcAngles() {
    bool activePrior = !head_.IsCanceled();
    if (activePrior && !head_.Simple()) {
        AddStartSpan();
    }
    GraphSpan*     prior    = &head_;
    GraphSpanBase* spanBase = head_.Next();
    while (spanBase != &tail_) {
        if (activePrior) {
            GraphAngle* priorAngle = this->GlobalState()->Allocator()->Make<GraphAngle>();
            priorAngle->Set(spanBase, prior);
            spanBase->SetFromAngle(priorAngle);
        }
        GraphSpan*     span   = spanBase->UpCast();
        bool           active = !span->IsCanceled();
        GraphSpanBase* next   = span->Next();
        if (active) {
            GraphAngle* angle = this->GlobalState()->Allocator()->Make<GraphAngle>();
            angle->Set(span, next);
            span->SetToAngle(angle);
        }
        activePrior = active;
        prior       = span;
        spanBase    = next;
    }
    if (activePrior && !tail_.Simple()) {
        AddEndSpan();
    }
}

/*
 * Please keep this in sync with debugClearAll()
 */

/**
 * @brief Discard every stored contact.
 */
void GraphSegment::ClearAll() {
    GraphSpan* span = &head_;
    do {
        this->ClearOne(span);
    } while ((span = span->Next()->UpCastable()));
    this->GlobalState()->Coincidence()->Release(this);
}

/*
 * Please keep this in sync with debugClearOne()
 */

/**
 * @brief Discard one contact from the active range.
 * @param span Split interval under consideration.
 */
void GraphSegment::ClearOne(GraphSpan* span) {
    span->SetWindValue(0);
    span->SetOppValue(0);
    this->MarkDone(span);
}

/**
 * @brief Detect a fragment whose controls have coalesced.
 * @param s First scalar operand.
 * @param e Second scalar operand.
 * @return Collapse status, including an error for an inconsistent interval.
 */
GraphSpanBase::Collapsed GraphSegment::CheckCollapse(double s, double e) const {
    const GraphSpanBase* span = &head_;
    do {
        GraphSpanBase::Collapsed result = span->CheckCollapse(s, e);
        if (GraphSpanBase::Collapsed::STATE_NO != result) {
            return result;
        }
    } while (span->UpCastable() && (span = span->UpCast()->Next()));
    return GraphSpanBase::Collapsed::STATE_NO;
}

/**
 * @brief Propagate the winding count across one directed span.
 * @param baseAngle Initial incidence for the angular walk.
 * @param nextAngle Next directed incidence in cyclic order.
 * @param includeType Winding contributions to consider during traversal.
 * @return True when the next count could be propagated.
 */
bool GraphSegment::ComputeOneSum(
    const GraphAngle*       baseAngle,
    GraphAngle*             nextAngle,
    GraphAngle::IncludeType includeType) {
    GraphSegment* baseSegment  = baseAngle->Segment();
    int           sumMiWinding = baseSegment->UpdateWindingReverse(baseAngle);
    int           sumSuWinding;
    bool          binary = includeType >= GraphAngle::BINARY_SINGLE;
    if (binary) {
        sumSuWinding = baseSegment->UpdateOppWindingReverse(baseAngle);
        if (baseSegment->Operand()) {
            using std::swap;
            swap(sumMiWinding, sumSuWinding);
        }
    }
    GraphSegment*  nextSegment = nextAngle->Segment();
    int            maxWinding, sumWinding;
    GraphSpanBase* last = nullptr;
    if (binary) {
        int oppMaxWinding, oppSumWinding;
        nextSegment->SetUpWindings(
            nextAngle->Start(),
            nextAngle->End(),
            &sumMiWinding,
            &sumSuWinding,
            &maxWinding,
            &sumWinding,
            &oppMaxWinding,
            &oppSumWinding);
        if (!nextSegment->MarkAngle(
                maxWinding, sumWinding, oppMaxWinding, oppSumWinding, nextAngle, &last)) {
            return false;
        }
    } else {
        nextSegment->SetUpWindings(
            nextAngle->Start(), nextAngle->End(), &sumMiWinding, &maxWinding, &sumWinding);
        if (!nextSegment->MarkAngle(maxWinding, sumWinding, nextAngle, &last)) {
            return false;
        }
    }
    nextAngle->SetLastMarked(last);
    return true;
}

/**
 * @brief Propagate the winding count in reverse traversal order.
 * @param baseAngle Initial incidence for the angular walk.
 * @param nextAngle Next directed incidence in cyclic order.
 * @param includeType Winding contributions to consider during traversal.
 * @return True when the preceding count could be propagated.
 */
bool GraphSegment::ComputeOneSumReverse(
    GraphAngle*             baseAngle,
    GraphAngle*             nextAngle,
    GraphAngle::IncludeType includeType) {
    GraphSegment* baseSegment  = baseAngle->Segment();
    int           sumMiWinding = baseSegment->UpdateWinding(baseAngle);
    int           sumSuWinding;
    bool          binary = includeType >= GraphAngle::BINARY_SINGLE;
    if (binary) {
        sumSuWinding = baseSegment->UpdateOppWinding(baseAngle);
        if (baseSegment->Operand()) {
            using std::swap;
            swap(sumMiWinding, sumSuWinding);
        }
    }
    GraphSegment*  nextSegment = nextAngle->Segment();
    int            maxWinding, sumWinding;
    GraphSpanBase* last = nullptr;
    if (binary) {
        int oppMaxWinding, oppSumWinding;
        nextSegment->SetUpWindings(
            nextAngle->End(),
            nextAngle->Start(),
            &sumMiWinding,
            &sumSuWinding,
            &maxWinding,
            &sumWinding,
            &oppMaxWinding,
            &oppSumWinding);
        if (!nextSegment->MarkAngle(
                maxWinding, sumWinding, oppMaxWinding, oppSumWinding, nextAngle, &last)) {
            return false;
        }
    } else {
        nextSegment->SetUpWindings(
            nextAngle->End(), nextAngle->Start(), &sumMiWinding, &maxWinding, &sumWinding);
        if (!nextSegment->MarkAngle(maxWinding, sumWinding, nextAngle, &last)) {
            return false;
        }
    }
    nextAngle->SetLastMarked(last);
    return true;
}

/*
 * at this point, the span is already ordered, or unorderable
 */

/**
 * @brief Propagate crossing counts around the incident angle ring.
 * @param start Start of the directed interval.
 * @param end End of the directed interval.
 * @param includeType Winding contributions to consider during traversal.
 * @return Signed crossing count or the unknown winding sentinel.
 */
int GraphSegment::ComputeSum(
    GraphSpanBase*          start,
    GraphSpanBase*          end,
    GraphAngle::IncludeType includeType) {
    GraphAngle* firstAngle = this->SpanToAngle(end, start);
    if (nullptr == firstAngle || nullptr == firstAngle->Next()) {
        return kNaN32;
    }

    /*
     * if all angles have a computed winding,
     * or if no adjacent angles are orderable,
     * or if adjacent orderable angles have no computed winding,
     * there's nothing to do
     * if two orderable angles are adjacent, and both are next to orderable angles,
     * and one has winding computed, transfer to the other
     */
    GraphAngle* baseAngle  = nullptr;
    bool        tryReverse = false;

    /*
     * look for counterclockwise transfers
     */
    GraphAngle* angle = firstAngle->Previous();
    GraphAngle* next  = angle->Next();
    firstAngle        = next;
    do {
        GraphAngle* prior = angle;
        angle             = next;
        next              = angle->Next();

        if (prior->Unorderable() || angle->Unorderable() || next->Unorderable()) {
            baseAngle = nullptr;
            continue;
        }
        int testWinding = angle->Starter()->WindSum();
        if (kMinS32 != testWinding) {
            baseAngle  = angle;
            tryReverse = true;
            continue;
        }
        if (baseAngle) {
            ComputeOneSum(baseAngle, angle, includeType);
            baseAngle = kMinS32 != angle->Starter()->WindSum() ? angle : nullptr;
        }
    } while (next != firstAngle);
    if (baseAngle && kMinS32 == firstAngle->Starter()->WindSum()) {
        firstAngle = baseAngle;
        tryReverse = true;
    }
    if (tryReverse) {
        baseAngle         = nullptr;
        GraphAngle* prior = firstAngle;
        do {
            angle = prior;
            prior = angle->Previous();

            next = angle->Next();
            if (prior->Unorderable() || angle->Unorderable() || next->Unorderable()) {
                baseAngle = nullptr;
                continue;
            }
            int testWinding = angle->Starter()->WindSum();
            if (kMinS32 != testWinding) {
                baseAngle = angle;
                continue;
            }
            if (baseAngle) {
                ComputeOneSumReverse(baseAngle, angle, includeType);
                baseAngle = kMinS32 != angle->Starter()->WindSum() ? angle : nullptr;
            }
        } while (prior != firstAngle);
    }
    return start->Starter(end)->WindSum();
}

/**
 * @brief Check whether the candidate is inside the represented range.
 * @param newT Parameter of the proposed split location.
 * @return True when the supplied value lies in the represented range.
 */
bool GraphSegment::Contains(double newT) const {
    const GraphSpanBase* spanBase = &head_;
    do {
        if (spanBase->PtT()->Contains(this, newT)) {
            return true;
        }
        if (spanBase == &tail_) {
            break;
        }
        spanBase = spanBase->UpCast()->Next();
    } while (true);
    return false;
}

/**
 * @brief Detach a no-longer-needed interval from the active chain.
 * @param span Split interval under consideration.
 */
void GraphSegment::Release(const GraphSpan* span) {
    if (span->Done()) {
        --done_count_;
    }
    --count_;
}

/*
 *  The M and S variable name parts stand for the operators.
 *    Mi stands for Minuend (see wiki subtraction, analogous to difference)
 *    Su stands for Subtrahend
 *  The Opp variable name part designates that the value is for the Opposite operator.
 *  Opposite values result from combining coincident spans.
 */

/**
 * @brief Select the next boundary in angular order under the binary predicate.
 * @param chase Unfinished junctions to revisit after this branch.
 * @param nextStart Initial location of the next directed edge.
 * @param nextEnd Terminal location of the next directed edge.
 * @param unsortable Set if a junction has no consistent cyclic ordering.
 * @param simple Whether the continuation has a single possible exit.
 * @param op Set predicate applied to the two interior states.
 * @param xorMiMask Fill mask for the minuend.
 * @param xorSuMask Fill mask for the subtrahend.
 * @return Borrowed graph segment within the current operation.
 */
GraphSegment* GraphSegment::FindNextOp(
    Buffer<GraphSpanBase*>* chase,
    GraphSpanBase**         nextStart,
    GraphSpanBase**         nextEnd,
    bool*                   unsortable,
    bool*                   simple,
    ContourPathOp           op,
    int                     xorMiMask,
    int                     xorSuMask) {
    GraphSpanBase* start = *nextStart;
    GraphSpanBase* end   = *nextEnd;

    int step = start->Step(end);

    /*
     * advances nextStart
     */
    GraphSegment* other = this->IsSimple(nextStart, &step);
    if ((*simple = other)) {
        /*
         * mark the smaller of startIndex, endIndex done, and all adjacent
         * spans with the same T value (but not 'other' spans)
         */
        GraphSpan* startSpan = start->Starter(end);
        if (startSpan->Done()) {
            return nullptr;
        }
        MarkDone(startSpan);
        *nextEnd = step > 0 ? (*nextStart)->UpCast()->Next() : (*nextStart)->Prev();
        return other;
    }
    GraphSpanBase* endNear = step > 0 ? (*nextStart)->UpCast()->Next() : (*nextStart)->Prev();

    /*
     * more than one viable candidate -- measure angles to find best
     */
    int  calcWinding = ComputeSum(start, endNear, GraphAngle::BINARY_OPP);
    bool sortable    = calcWinding != kNaN32;
    if (!sortable) {
        *unsortable = true;
        MarkDone(start->Starter(end));
        return nullptr;
    }
    GraphAngle* angle = this->SpanToAngle(end, start);
    if (angle->Unorderable()) {
        *unsortable = true;
        MarkDone(start->Starter(end));
        return nullptr;
    }
    int sumMiWinding = UpdateWinding(end, start);
    if (sumMiWinding == kMinS32) {
        *unsortable = true;
        MarkDone(start->Starter(end));
        return nullptr;
    }
    int sumSuWinding = UpdateOppWinding(end, start);
    if (Operand()) {
        using std::swap;
        swap(sumMiWinding, sumSuWinding);
    }
    GraphAngle*       nextAngle  = angle->Next();
    const GraphAngle* foundAngle = nullptr;
    bool              foundDone  = false;

    /*
     * iterate through the angle, and compute everyone's winding
     */
    GraphSegment* nextSegment;
    int           activeCount = 0;
    do {
        nextSegment      = nextAngle->Segment();
        bool activeAngle = nextSegment->ActiveOp(
            xorMiMask,
            xorSuMask,
            nextAngle->Start(),
            nextAngle->End(),
            op,
            &sumMiWinding,
            &sumSuWinding);
        if (activeAngle) {
            ++activeCount;
            if (!foundAngle || (foundDone && activeCount & 1)) {
                foundAngle = nextAngle;
                foundDone  = nextSegment->Done(nextAngle);
            }
        }
        if (nextSegment->Done()) {
            continue;
        }
        if (!activeAngle) {
            (void)nextSegment->MarkAndChaseDone(nextAngle->Start(), nextAngle->End(), nullptr);
        }
        GraphSpanBase* last = nextAngle->LastMarked();
        if (last) {
            *chase->Append() = last;
        }
    } while ((nextAngle = nextAngle->Next()) != angle);
    start->Segment()->MarkDone(start->Starter(end));
    if (!foundAngle) {
        return nullptr;
    }
    *nextStart  = foundAngle->Start();
    *nextEnd    = foundAngle->End();
    nextSegment = foundAngle->Segment();
    return nextSegment;
}

/**
 * @brief Select the next boundary where signed winding crosses zero.
 * @param chase Unfinished junctions to revisit after this branch.
 * @param nextStart Initial location of the next directed edge.
 * @param nextEnd Terminal location of the next directed edge.
 * @param unsortable Set if a junction has no consistent cyclic ordering.
 * @return Borrowed graph segment within the current operation.
 */
GraphSegment* GraphSegment::FindNextWinding(
    Buffer<GraphSpanBase*>* chase,
    GraphSpanBase**         nextStart,
    GraphSpanBase**         nextEnd,
    bool*                   unsortable) {
    GraphSpanBase* start = *nextStart;
    GraphSpanBase* end   = *nextEnd;

    int step = start->Step(end);

    /*
     * advances nextStart
     */
    GraphSegment* other = this->IsSimple(nextStart, &step);
    if (other) {
        /*
         * mark the smaller of startIndex, endIndex done, and all adjacent
         * spans with the same T value (but not 'other' spans)
         */
        GraphSpan* startSpan = start->Starter(end);
        if (startSpan->Done()) {
            return nullptr;
        }
        MarkDone(startSpan);
        *nextEnd = step > 0 ? (*nextStart)->UpCast()->Next() : (*nextStart)->Prev();
        return other;
    }
    GraphSpanBase* endNear = step > 0 ? (*nextStart)->UpCast()->Next() : (*nextStart)->Prev();

    /*
     * more than one viable candidate -- measure angles to find best
     */
    int  calcWinding = ComputeSum(start, endNear, GraphAngle::UNARY_WINDING);
    bool sortable    = calcWinding != kNaN32;
    if (!sortable) {
        *unsortable = true;
        MarkDone(start->Starter(end));
        return nullptr;
    }
    GraphAngle* angle = this->SpanToAngle(end, start);
    if (angle->Unorderable()) {
        *unsortable = true;
        MarkDone(start->Starter(end));
        return nullptr;
    }
    int               sumWinding = UpdateWinding(end, start);
    GraphAngle*       nextAngle  = angle->Next();
    const GraphAngle* foundAngle = nullptr;
    bool              foundDone  = false;

    /*
     * iterate through the angle, and compute everyone's winding
     */
    GraphSegment* nextSegment;
    int           activeCount = 0;
    do {
        nextSegment = nextAngle->Segment();
        bool activeAngle =
            nextSegment->ActiveWinding(nextAngle->Start(), nextAngle->End(), &sumWinding);
        if (activeAngle) {
            ++activeCount;
            if (!foundAngle || (foundDone && activeCount & 1)) {
                foundAngle = nextAngle;
                foundDone  = nextSegment->Done(nextAngle);
            }
        }
        if (nextSegment->Done()) {
            continue;
        }
        if (!activeAngle) {
            (void)nextSegment->MarkAndChaseDone(nextAngle->Start(), nextAngle->End(), nullptr);
        }
        GraphSpanBase* last = nextAngle->LastMarked();
        if (last) {
            *chase->Append() = last;
        }
    } while ((nextAngle = nextAngle->Next()) != angle);
    start->Segment()->MarkDone(start->Starter(end));
    if (!foundAngle) {
        return nullptr;
    }
    *nextStart  = foundAngle->Start();
    *nextEnd    = foundAngle->End();
    nextSegment = foundAngle->Segment();
    return nextSegment;
}

/**
 * @brief Select the next unfinished interval with odd crossing parity.
 * @param nextStart Initial location of the next directed edge.
 * @param nextEnd Terminal location of the next directed edge.
 * @param unsortable Set if a junction has no consistent cyclic ordering.
 * @return Borrowed graph segment within the current operation.
 */
GraphSegment*
GraphSegment::FindNextXor(GraphSpanBase** nextStart, GraphSpanBase** nextEnd, bool* unsortable) {
    GraphSpanBase* start = *nextStart;
    GraphSpanBase* end   = *nextEnd;

    int step = start->Step(end);

    /*
     * advances nextStart
     */
    GraphSegment* other = this->IsSimple(nextStart, &step);
    if (other) {
        /*
         * mark the smaller of startIndex, endIndex done, and all adjacent
         * spans with the same T value (but not 'other' spans)
         */
        GraphSpan* startSpan = start->Starter(end);
        if (startSpan->Done()) {
            return nullptr;
        }
        MarkDone(startSpan);
        *nextEnd = step > 0 ? (*nextStart)->UpCast()->Next() : (*nextStart)->Prev();
        return other;
    }

    GraphAngle* angle = this->SpanToAngle(end, start);
    if (!angle || angle->Unorderable()) {
        *unsortable = true;
        MarkDone(start->Starter(end));
        return nullptr;
    }
    GraphAngle*       nextAngle  = angle->Next();
    const GraphAngle* foundAngle = nullptr;
    bool              foundDone  = false;

    /*
     * iterate through the angle, and compute everyone's winding
     */
    GraphSegment* nextSegment;
    int           activeCount = 0;
    do {
        if (!nextAngle) {
            return nullptr;
        }
        nextSegment = nextAngle->Segment();
        ++activeCount;
        if (!foundAngle || (foundDone && activeCount & 1)) {
            foundAngle = nextAngle;
            if (!(foundDone = nextSegment->Done(nextAngle))) {
                break;
            }
        }
        nextAngle = nextAngle->Next();
    } while (nextAngle != angle);
    start->Segment()->MarkDone(start->Starter(end));
    if (!foundAngle) {
        return nullptr;
    }
    *nextStart  = foundAngle->Start();
    *nextEnd    = foundAngle->End();
    nextSegment = foundAngle->Segment();
    return nextSegment;
}

/**
 * @brief Read the shared state of this operation.
 * @return Borrowed shared state of this operation within this operation.
 */
GraphGlobalState* GraphSegment::GlobalState() const {
    return Contour()->GlobalState();
}

/**
 * @brief Initialize the state required before the first traversal.
 * @param pts Control points in path order.
 * @param weight Middle control weight, ignored for polynomial segments.
 * @param contour Contour owning the source edge.
 * @param verb Command selecting the curve degree and storage layout.
 */
void GraphSegment::Init(
    FloatPoint        pts[],
    Scalar            weight,
    GraphContour*     contour,
    ContourPath::Verb verb) {
    contour_            = contour;
    next_               = nullptr;
    pts_                = pts;
    weight_             = weight;
    verb_               = verb;
    count_              = 0;
    done_count_         = 0;
    visited_            = false;
    GraphSpan* zeroSpan = &head_;
    zeroSpan->Init(this, nullptr, 0, pts_[0]);
    GraphSpanBase* oneSpan = &tail_;
    zeroSpan->SetNext(oneSpan);
    oneSpan->InitBase(this, zeroSpan, 1, pts_[GraphVerbToPoints(verb_)]);
}

/**
 * @brief Test whether the geometry is close.
 * @param t Normalized curve parameter.
 * @param opp Corresponding geometry on the other side of the contact.
 * @return True when the geometry is close.
 */
bool GraphSegment::IsClose(double t, const GraphSegment* opp) const {
    DoublePoint  cPt  = this->DPtAtT(t);
    DoubleVector dxdy = (*kCurveDSlopeAtT[this->Verb()])(this->Pts(), this->Weight(), t);
    DLine        perp = {
        {cPt, {cPt.x_ + dxdy.y_, cPt.y_ - dxdy.x_}}
    };
    Intersections i;
    (*kCurveIntersectRay[opp->Verb()])(opp->Pts(), opp->Weight(), perp, &i);
    int used = i.Used();
    for (int index = 0; index < used; ++index) {
        if (cPt.RoughlyEqual(i.Pt(index))) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Check whether crossing parity determines membership.
 * @return True when the fill convention counts crossings modulo two.
 */
bool GraphSegment::IsXor() const {
    return contour_->IsXor();
}

/**
 * @brief Mark every remaining interval as consumed.
 */
void GraphSegment::MarkAllDone() {
    GraphSpan* span = this->Head();
    do {
        this->MarkDone(span);
    } while ((span = span->Next()->UpCastable()));
}

/**
 * @brief Consume the current edge and continue along unambiguous junctions.
 * @param start Start of the directed interval.
 * @param end End of the directed interval.
 * @param found Indicates whether a matching entry was found.
 * @return True when all reachable unambiguous spans could be marked.
 */
bool GraphSegment::MarkAndChaseDone(
    GraphSpanBase*  start,
    GraphSpanBase*  end,
    GraphSpanBase** found) {
    int        step    = start->Step(end);
    GraphSpan* minSpan = start->Starter(end);
    MarkDone(minSpan);
    GraphSpanBase* last      = nullptr;
    GraphSegment*  other     = this;
    GraphSpan*     priorDone = nullptr;
    GraphSpan*     lastDone  = nullptr;
    int            safetyNet = 1000;
    while ((other = other->NextChase(&start, &step, &minSpan, &last))) {
        if (!--safetyNet) {
            return false;
        }
        if (other->Done()) {
            break;
        }
        if (lastDone == minSpan || priorDone == minSpan) {
            if (found) {
                *found = nullptr;
            }
            return true;
        }
        other->MarkDone(minSpan);
        priorDone = lastDone;
        lastDone  = minSpan;
    }
    if (found) {
        *found = last;
    }
    return true;
}

/**
 * @brief Carry signed crossing counts through unambiguous junctions.
 * @param start Start of the directed interval.
 * @param end End of the directed interval.
 * @param winding Signed crossing count for the current operand.
 * @param lastPtr Receives the final node in the chain.
 * @return True when crossing counts agree along the continuation.
 */
bool GraphSegment::MarkAndChaseWinding(
    GraphSpanBase*  start,
    GraphSpanBase*  end,
    int             winding,
    GraphSpanBase** lastPtr) {
    GraphSpan*     spanStart = start->Starter(end);
    int            step      = start->Step(end);
    bool           success   = MarkWinding(spanStart, winding);
    GraphSpanBase* last      = nullptr;
    GraphSegment*  other     = this;
    int            safetyNet = 1000;
    while ((other = other->NextChase(&start, &step, &spanStart, &last))) {
        if (!--safetyNet) {
            return false;
        }
        if (spanStart->WindSum() != kMinS32) {
            break;
        }
        (void)other->MarkWinding(spanStart, winding);
    }
    if (lastPtr) {
        *lastPtr = last;
    }
    return success;
}

/**
 * @brief Carry signed crossing counts through unambiguous junctions.
 * @param start Start of the directed interval.
 * @param end End of the directed interval.
 * @param winding Signed crossing count for the current operand.
 * @param oppWinding Signed crossing count for the other operand.
 * @param lastPtr Receives the final node in the chain.
 * @return True when crossing counts agree along the continuation.
 */
bool GraphSegment::MarkAndChaseWinding(
    GraphSpanBase*  start,
    GraphSpanBase*  end,
    int             winding,
    int             oppWinding,
    GraphSpanBase** lastPtr) {
    GraphSpan*     spanStart = start->Starter(end);
    int            step      = start->Step(end);
    bool           success   = MarkWinding(spanStart, winding, oppWinding);
    GraphSpanBase* last      = nullptr;
    GraphSegment*  other     = this;
    int            safetyNet = 1000;
    while ((other = other->NextChase(&start, &step, &spanStart, &last))) {
        if (!--safetyNet) {
            return false;
        }
        if (spanStart->WindSum() != kMinS32) {
            if (this->Operand() == other->Operand()) {
                if (spanStart->WindSum() != winding || spanStart->OppSum() != oppWinding) {
                    this->GlobalState()->SetWindingFailed();

                    /*
                     * ... but let it succeed anyway
                     */
                    return true;
                }
            } else {
                if (spanStart->WindSum() != oppWinding) {
                    return false;
                }
                if (spanStart->OppSum() != winding) {
                    return false;
                }
            }

            break;
        }
        if (this->Operand() == other->Operand()) {
            (void)other->MarkWinding(spanStart, winding, oppWinding);
        } else {
            (void)other->MarkWinding(spanStart, oppWinding, winding);
        }
    }
    if (lastPtr) {
        *lastPtr = last;
    }
    return success;
}

/**
 * @brief Carry winding counts to the next angular incidence.
 * @param maxWinding Largest signed crossing count encountered so far.
 * @param sumWinding Running signed count for this operand.
 * @param angle Incident direction at the junction.
 * @param result Destination for the selected candidate.
 * @return True when winding propagation succeeded at the junction.
 */
bool GraphSegment::MarkAngle(
    int               maxWinding,
    int               sumWinding,
    const GraphAngle* angle,
    GraphSpanBase**   result) {
    if (UseInnerWinding(maxWinding, sumWinding)) {
        maxWinding = sumWinding;
    }
    if (!MarkAndChaseWinding(angle->Start(), angle->End(), maxWinding, result)) {
        return false;
    }
    return true;
}

/**
 * @brief Carry winding counts to the next angular incidence.
 * @param maxWinding Largest signed crossing count encountered so far.
 * @param sumWinding Running signed count for this operand.
 * @param oppMaxWinding Largest signed crossing count for the opposite input.
 * @param oppSumWinding Running signed count for the opposite operand.
 * @param angle Incident direction at the junction.
 * @param result Destination for the selected candidate.
 * @return True when winding propagation succeeded at the junction.
 */
bool GraphSegment::MarkAngle(
    int               maxWinding,
    int               sumWinding,
    int               oppMaxWinding,
    int               oppSumWinding,
    const GraphAngle* angle,
    GraphSpanBase**   result) {
    if (UseInnerWinding(maxWinding, sumWinding)) {
        maxWinding = sumWinding;
    }
    if (oppMaxWinding != oppSumWinding && UseInnerWinding(oppMaxWinding, oppSumWinding)) {
        oppMaxWinding = oppSumWinding;
    }

    /*
     * caller doesn't require that this marks anything
     */
    if (!MarkAndChaseWinding(angle->Start(), angle->End(), maxWinding, oppMaxWinding, result)) {
        return false;
    }
    return true;
}

/**
 * @brief Mark the selected span as consumed.
 * @param span Split interval under consideration.
 */
void GraphSegment::MarkDone(GraphSpan* span) {
    if (span->Done()) {
        return;
    }
    span->SetDone(true);
    ++done_count_;
}

/**
 * @brief Store the classified counts on the directed interval.
 * @param span Split interval under consideration.
 * @param winding Signed crossing count for the current operand.
 * @return True when the supplied count agrees with the existing classification.
 */
bool GraphSegment::MarkWinding(GraphSpan* span, int winding) {
    if (span->Done()) {
        return false;
    }
    span->SetWindSum(winding);
    return true;
}

/**
 * @brief Store the classified counts on the directed interval.
 * @param span Split interval under consideration.
 * @param winding Signed crossing count for the current operand.
 * @param oppWinding Signed crossing count for the other operand.
 * @return True when the supplied count agrees with the existing classification.
 */
bool GraphSegment::MarkWinding(GraphSpan* span, int winding, int oppWinding) {
    if (span->Done()) {
        return false;
    }
    span->SetWindSum(winding);
    span->SetOppSum(oppWinding);
    return true;
}

/**
 * @brief Compare a candidate with the current contact.
 * @param base Reference crossing used to classify subsequent hits.
 * @param testParent Owning collection of the test interval.
 * @param testT Parameter of the comparison point.
 * @param testPt Candidate point in path coordinates.
 * @return True when the candidate agrees with the stored contact.
 */
bool GraphSegment::Match(
    const GraphPtT*     base,
    const GraphSegment* testParent,
    double              testT,
    const FloatPoint&   testPt) const {
    if (this == testParent) {
        if (PreciselyEqual(base->t_, testT)) {
            return true;
        }
    }
    if (!DoublePoint::ApproximatelyEqual(testPt, base->pt_)) {
        return false;
    }
    return this != testParent || !this->PtsDisjoint(base->t_, base->pt_, testT, testPt);
}

/**
 * @brief Record the last.
 * @param last Final candidate in traversal order.
 * @param endSpan Interval at the terminal location.
 * @return Borrowed graph segment within the current operation.
 */
static GraphSegment* SetLast(GraphSpanBase** last, GraphSpanBase* endSpan) {
    if (last) {
        *last = endSpan;
    }
    return nullptr;
}

/**
 * @brief Follow the next unambiguous continuation of the span.
 * @param startPtr Start location updated as traversal advances.
 * @param stepPtr Receives the selected traversal direction.
 * @param minPtr Receives the position of the minimum.
 * @param last Final candidate in traversal order.
 * @return Borrowed graph segment within the current operation.
 */
GraphSegment* GraphSegment::NextChase(
    GraphSpanBase** startPtr,
    int*            stepPtr,
    GraphSpan**     minPtr,
    GraphSpanBase** last) const {
    GraphSpanBase* origStart = *startPtr;
    int            step      = *stepPtr;
    GraphSpanBase* endSpan   = step > 0 ? origStart->UpCast()->Next() : origStart->Prev();

    GraphAngle*    angle = step > 0 ? endSpan->FromAngle() : endSpan->UpCast()->ToAngle();
    GraphSpanBase* foundSpan;
    GraphSpanBase* otherEnd;
    GraphSegment*  other;
    if (angle == nullptr) {
        if (endSpan->T() != 0 && endSpan->T() != 1) {
            return nullptr;
        }
        GraphPtT* otherPtT = endSpan->PtT()->Next();
        other              = otherPtT->Segment();
        foundSpan          = otherPtT->Span();
        otherEnd = step > 0 ? foundSpan->UpCastable() ? foundSpan->UpCast()->Next() : nullptr
                            : foundSpan->Prev();
    } else {
        int loopCount = angle->LoopCount();
        if (loopCount > 2) {
            return SetLast(last, endSpan);
        }
        const GraphAngle* next = angle->Next();
        if (nullptr == next) {
            return nullptr;
        }
        other     = next->Segment();
        foundSpan = endSpan = next->Start();
        otherEnd            = next->End();
    }
    if (!otherEnd) {
        return nullptr;
    }
    int foundStep = foundSpan->Step(otherEnd);
    if (*stepPtr != foundStep) {
        return SetLast(last, endSpan);
    }

    GraphSpan* origMin  = step < 0 ? origStart->Prev() : origStart->UpCast();
    GraphSpan* foundMin = foundSpan->Starter(otherEnd);
    if (foundMin->WindValue() != origMin->WindValue() ||
        foundMin->OppValue() != origMin->OppValue()) {
        return SetLast(last, endSpan);
    }
    *startPtr = foundSpan;
    *stepPtr  = foundStep;
    if (minPtr) {
        *minPtr = foundMin;
    }
    return other;
}

/**
 * @brief Clear the marker for a previously traversed branch.
 * @param span Split interval under consideration.
 */
void GraphSegment::ClearVisited(GraphSpanBase* span) {
    /*
     * reset visited flag back to false
     */
    do {
        GraphPtT *ptT = span->PtT(), *stopPtT = ptT;
        while ((ptT = ptT->Next()) != stopPtT) {
            GraphSegment* opp = ptT->Segment();
            opp->ResetVisited();
        }
    } while (!span->Final() && (span = span->UpCast()->Next()));
}

/*
 * Please keep this in sync with debugMissingCoincidence()
 * look for pairs of undetected coincident curves
 * assumes that segments going in have visited flag clear
 * Even though pairs of curves correct detect coincident runs, a run may be missed
 * if the coincidence is a product of multiple intersections. For instance, given
 * curves A, B, and C:
 * A-B intersect at a point 1; A-C and B-C intersect at point 2, so near
 * the end of C that the intersection is replaced with the end of C.
 * Even though A-B correctly do not detect an intersection at point 2,
 * the resulting run from point 1 to point 2 is coincident on A and B.
 */

/**
 * @brief Detect shared intervals implied by adjacent contacts.
 * @return True when additional shared intervals were inferred.
 */
bool GraphSegment::MissingCoincidence() {
    if (this->Done()) {
        return false;
    }
    GraphSpan*     prior     = nullptr;
    GraphSpanBase* spanBase  = &head_;
    bool           result    = false;
    int            safetyNet = 1000;
    do {
        GraphPtT *ptT = spanBase->PtT(), *spanStopPtT = ptT;

        while ((ptT = ptT->Next()) != spanStopPtT) {
            if (!--safetyNet) {
                return false;
            }
            if (ptT->Deleted()) {
                continue;
            }
            GraphSegment* opp = ptT->Span()->Segment();
            if (opp->Done()) {
                continue;
            }

            /*
             * when opp is encounted the 1st time, continue; on 2nd encounter, look for coincidence
             */
            if (!opp->Visited()) {
                continue;
            }
            if (spanBase == &head_) {
                continue;
            }
            if (ptT->Segment() == this) {
                continue;
            }
            GraphSpan* span = spanBase->UpCastable();

            /*
             * FIXME?: this assumes that if the opposite segment is coincident then no more
             * coincidence needs to be detected. This may not be true.
             */
            if (span && span->ContainsCoincidence(opp)) {
                continue;
            }
            if (spanBase->ContainsCoinEnd(opp)) {
                continue;
            }
            GraphPtT *priorPtT = nullptr, *priorStopPtT;

            /*
             * find prior span containing opp segment
             */
            GraphSegment* priorOpp  = nullptr;
            GraphSpan*    priorTest = spanBase->Prev();
            while (!priorOpp && priorTest) {
                priorStopPtT = priorPtT = priorTest->PtT();
                while ((priorPtT = priorPtT->Next()) != priorStopPtT) {
                    if (priorPtT->Deleted()) {
                        continue;
                    }
                    GraphSegment* segment = priorPtT->Span()->Segment();
                    if (segment == opp) {
                        prior    = priorTest;
                        priorOpp = opp;
                        break;
                    }
                }
                priorTest = priorTest->Prev();
            }
            if (!priorOpp) {
                continue;
            }
            if (priorPtT == ptT) {
                continue;
            }
            GraphPtT* oppStart = prior->PtT();
            GraphPtT* oppEnd   = spanBase->PtT();
            bool      swapped  = priorPtT->t_ > ptT->t_;
            if (swapped) {
                using std::swap;
                swap(priorPtT, ptT);
                swap(oppStart, oppEnd);
            }
            GraphCoincidence* coincidences = this->GlobalState()->Coincidence();
            GraphPtT*         rootPriorPtT = priorPtT->Span()->PtT();
            GraphPtT*         rootPtT      = ptT->Span()->PtT();
            GraphPtT*         rootOppStart = oppStart->Span()->PtT();
            GraphPtT*         rootOppEnd   = oppEnd->Span()->PtT();
            if (coincidences->Contains(rootPriorPtT, rootPtT, rootOppStart, rootOppEnd)) {
                goto swapBack;
            }
            if (this->TestForCoincidence(rootPriorPtT, rootPtT, prior, spanBase, opp)) {
                /*
                 * mark coincidence
                 */
                if (!coincidences->Extend(rootPriorPtT, rootPtT, rootOppStart, rootOppEnd)) {
                    coincidences->Add(rootPriorPtT, rootPtT, rootOppStart, rootOppEnd);
                }
                result = true;
            }
        swapBack:
            if (swapped) {
                using std::swap;
                swap(priorPtT, ptT);
            }
        }
    } while ((spanBase = spanBase->Final() ? nullptr : spanBase->UpCast()->Next()));
    ClearVisited(&head_);
    return result;
}

/*
 * please keep this in sync with debugMoveMultiples()
 * if a span has more than one intersection, merge the other segments' span as needed
 */

/**
 * @brief Combine multiple parameter records at one geometric location.
 * @return True when multiple contacts could be aligned.
 */
bool GraphSegment::MoveMultiples() {
    GraphSpanBase* test = &head_;
    do {
        int addCount = test->SpanAddsCount();

        /*
         * FAIL_IF(addCount < 1);
         */
        if (addCount <= 1) {
            continue;
        }
        GraphPtT* startPtT    = test->PtT();
        GraphPtT* testPtT     = startPtT;
        int       safetyHatch = 1000;

        /*
         * iterate through all spans associated with start
         */
        do {
            if (!--safetyHatch) {
                return false;
            }
            GraphSpanBase* oppSpan = testPtT->Span();
            if (oppSpan->SpanAddsCount() == addCount) {
                continue;
            }
            if (oppSpan->Deleted()) {
                continue;
            }
            GraphSegment* oppSegment = oppSpan->Segment();
            if (oppSegment == this) {
                continue;
            }

            /*
             * find range of spans to consider merging
             */
            GraphSpanBase* oppPrev  = oppSpan;
            GraphSpanBase* oppFirst = oppSpan;
            while ((oppPrev = oppPrev->Prev())) {
                if (!RoughlyEqual(oppPrev->T(), oppSpan->T())) {
                    break;
                }
                if (oppPrev->SpanAddsCount() == addCount) {
                    continue;
                }
                if (oppPrev->Deleted()) {
                    continue;
                }
                oppFirst = oppPrev;
            }
            GraphSpanBase* oppNext = oppSpan;
            GraphSpanBase* oppLast = oppSpan;
            while ((oppNext = oppNext->Final() ? nullptr : oppNext->UpCast()->Next())) {
                if (!RoughlyEqual(oppNext->T(), oppSpan->T())) {
                    break;
                }
                if (oppNext->SpanAddsCount() == addCount) {
                    continue;
                }
                if (oppNext->Deleted()) {
                    continue;
                }
                oppLast = oppNext;
            }
            if (oppFirst == oppLast) {
                continue;
            }
            GraphSpanBase* oppTest = oppFirst;
            do {
                if (oppTest == oppSpan) {
                    continue;
                }

                /*
                 * check to see if the candidate meets specific criteria:
                 * it contains spans of segments in test's loop but not including 'this'
                 */
                GraphPtT* oppStartPtT = oppTest->PtT();
                GraphPtT* oppPtT      = oppStartPtT;
                while ((oppPtT = oppPtT->Next()) != oppStartPtT) {
                    GraphSegment* oppPtTSegment = oppPtT->Segment();
                    if (oppPtTSegment == this) {
                        goto tryNextSpan;
                    }
                    GraphPtT* matchPtT = startPtT;
                    do {
                        if (matchPtT->Segment() == oppPtTSegment) {
                            goto foundMatch;
                        }
                    } while ((matchPtT = matchPtT->Next()) != startPtT);
                    goto tryNextSpan;

                /*
                 * merge oppTest and oppSpan
                 */
                foundMatch:
                    oppTest->MergeMatches(oppSpan);
                    oppTest->AddOpp(oppSpan);
                    goto checkNextSpan;
                }
            tryNextSpan:
                continue;
            } while (oppTest != oppLast && (oppTest = oppTest->UpCast()->Next()));
        } while ((testPtT = testPtT->Next()) != startPtT);
    checkNextSpan:
        continue;
    } while ((test = test->Final() ? nullptr : test->UpCast()->Next()));
    return true;
}

/*
 * adjacent spans may have points close by
 */

/**
 * @brief Test whether neighboring intervals can share a split location.
 * @param refSpan Reference interval for the comparison.
 * @param checkSpan Interval to test for participation in the overlap.
 * @param found Indicates whether a matching entry was found.
 * @return True when the intervals are close enough to test for merging.
 */
bool GraphSegment::SpansNearby(
    const GraphSpanBase* refSpan,
    const GraphSpanBase* checkSpan,
    bool*                found) const {
    const GraphPtT* refHead   = refSpan->PtT();
    const GraphPtT* checkHead = checkSpan->PtT();

    /*
     * if the first pt pair from adjacent spans are far apart, assume that all are far enough apart
     */
    if (!DoublePoint::WayRoughlyEqual(refHead->pt_, checkHead->pt_)) {
        *found = false;
        return true;
    }

    /*
     * check only unique points
     */
    Scalar          distSqBest = kScalarMax;
    const GraphPtT* refBest    = nullptr;
    const GraphPtT* checkBest  = nullptr;
    const GraphPtT* ref        = refHead;
    do {
        if (ref->Deleted()) {
            continue;
        }
        while (ref->PtAlreadySeen(refHead)) {
            ref = ref->Next();
            if (ref == refHead) {
                goto doneCheckingDistance;
            }
        }
        const GraphPtT*     check  = checkHead;
        const GraphSegment* refSeg = ref->Segment();

        /*
         * defend against infinite loops
         */
        int escapeHatch = 100;
        do {
            if (check->Deleted()) {
                continue;
            }
            while (check->PtAlreadySeen(checkHead)) {
                check = check->Next();
                if (check == checkHead) {
                    goto nextRef;
                }
            }
            Scalar distSq = FloatPointPriv::DistanceToSqd(ref->pt_, check->pt_);
            if (distSqBest > distSq &&
                (refSeg != check->Segment() || !refSeg->PtsDisjoint(*ref, *check))) {
                distSqBest = distSq;
                refBest    = ref;
                checkBest  = check;
            }
            if (--escapeHatch <= 0) {
                return false;
            }
        } while ((check = check->Next()) != checkHead);
    nextRef:
        continue;
    } while ((ref = ref->Next()) != refHead);
doneCheckingDistance:
    *found = checkBest && refBest->Segment()->Match(
                              refBest, checkBest->Segment(), checkBest->t_, checkBest->pt_);
    return true;
}

/*
 * Please keep this function in sync with debugMoveNearby()
 * Move nearby t values and pts so they all hang off the same span. Alignment happens later.
 */

/**
 * @brief Reconcile neighboring split locations within numerical precision.
 * @return True when adjacent contacts could be reconciled.
 */
bool GraphSegment::MoveNearby() {
    /*
     * release undeleted spans pointing to this seg that are linked to the primary span
     */
    GraphSpanBase* spanBase = &head_;

    /*
     * the largest count for a regular test is 50; for a fuzzer, 500
     */
    int escapeHatch = 9999;
    do {
        GraphPtT*       ptT     = spanBase->PtT();
        const GraphPtT* headPtT = ptT;
        while ((ptT = ptT->Next()) != headPtT) {
            if (!--escapeHatch) {
                return false;
            }
            GraphSpanBase* test = ptT->Span();
            if (ptT->Segment() == this && !ptT->Deleted() && test != spanBase &&
                test->PtT() == ptT) {
                if (test->Final()) {
                    if (spanBase == &head_) {
                        this->ClearAll();
                        return true;
                    }
                    spanBase->UpCast()->Release(ptT);
                } else if (test->Prev()) {
                    test->UpCast()->Release(headPtT);
                }
                break;
            }
        }
        spanBase = spanBase->UpCast()->Next();
    } while (!spanBase->Final());

    /*
     * This loop looks for adjacent spans which are near by
     */
    spanBase = &head_;

    /*
     * iterate through all spans associated with start
     */
    do {
        GraphSpanBase* test = spanBase->UpCast()->Next();
        bool           found;
        if (!this->SpansNearby(spanBase, test, &found)) {
            return false;
        }
        if (found) {
            if (test->Final()) {
                if (spanBase->Prev()) {
                    test->Merge(spanBase->UpCast());
                } else {
                    this->ClearAll();
                    return true;
                }
            } else {
                spanBase->Merge(test->UpCast());
            }
        }
        spanBase = test;
    } while (!spanBase->Final());
    return true;
}

/**
 * @brief Read the second-operand flag.
 * @return True when the edge belongs to the second input.
 */
bool GraphSegment::Operand() const {
    return contour_->Operand();
}

/**
 * @brief Read the parity flag of the other operand.
 * @return True when the other operand uses parity.
 */
bool GraphSegment::OppXor() const {
    return contour_->OppXor();
}

/**
 * @brief Reject controls occupying disjoint regions.
 * @param t1 First curve parameter.
 * @param pt1 First control of the candidate edge.
 * @param t2 Second curve parameter.
 * @param pt2 Second control of the candidate edge.
 * @return True when the control bounds exclude contact.
 */
bool GraphSegment::PtsDisjoint(double t1, const FloatPoint& pt1, double t2, const FloatPoint& pt2)
    const {
    if (verb_ == ContourPath::LINE_VERB) {
        return false;
    }

    /*
     * quads (and cubics) can loop back to nearly a line so that an opposite curve
     * hits in two places with very different t values.
     * OPTIMIZATION: curves could be preflighted so that, for example, something like
     * 'controls contained by ends' could avoid this check for common curves
     * 'ends are extremes in x or y' is cheaper to compute and real-world common
     * on the other hand, the below check is relatively inexpensive
     */
    double     midT     = (t1 + t2) / 2;
    FloatPoint midPt    = this->PtAtT(midT);
    double     seDistSq = std::max(FloatPointPriv::DistanceToSqd(pt1, pt2) * 2, FLT_EPSILON * 2);
    return FloatPointPriv::DistanceToSqd(midPt, pt1) > seDistSq ||
           FloatPointPriv::DistanceToSqd(midPt, pt2) > seDistSq;
}

/**
 * @brief Initialize the crossing counts for both operands.
 * @param start Start of the directed interval.
 * @param end End of the directed interval.
 * @param sumMiWinding Running signed count for the minuend.
 * @param maxWinding Largest signed crossing count encountered so far.
 * @param sumWinding Running signed count for this operand.
 */
void GraphSegment::SetUpWindings(
    GraphSpanBase* start,
    GraphSpanBase* end,
    int*           sumMiWinding,
    int*           maxWinding,
    int*           sumWinding) {
    int deltaSum = SpanSign(start, end);
    *maxWinding  = *sumMiWinding;
    *sumWinding  = *sumMiWinding -= deltaSum;
}

/**
 * @brief Initialize the crossing counts for both operands.
 * @param start Start of the directed interval.
 * @param end End of the directed interval.
 * @param sumMiWinding Running signed count for the minuend.
 * @param sumSuWinding Running signed count for the subtrahend.
 * @param maxWinding Largest signed crossing count encountered so far.
 * @param sumWinding Running signed count for this operand.
 * @param oppMaxWinding Largest signed crossing count for the opposite input.
 * @param oppSumWinding Running signed count for the opposite operand.
 */
void GraphSegment::SetUpWindings(
    GraphSpanBase* start,
    GraphSpanBase* end,
    int*           sumMiWinding,
    int*           sumSuWinding,
    int*           maxWinding,
    int*           sumWinding,
    int*           oppMaxWinding,
    int*           oppSumWinding) {
    int deltaSum    = SpanSign(start, end);
    int oppDeltaSum = OppSign(start, end);
    if (Operand()) {
        *maxWinding    = *sumSuWinding;
        *sumWinding    = *sumSuWinding -= deltaSum;
        *oppMaxWinding = *sumMiWinding;
        *oppSumWinding = *sumMiWinding -= oppDeltaSum;
    } else {
        *maxWinding    = *sumMiWinding;
        *sumWinding    = *sumMiWinding -= deltaSum;
        *oppMaxWinding = *sumSuWinding;
        *oppSumWinding = *sumSuWinding -= oppDeltaSum;
    }
}

/**
 * @brief Establish the cyclic order of the incident half-edges.
 * @return True when each incident edge was placed in cyclic order.
 */
bool GraphSegment::SortAngles() {
    GraphSpanBase* span = &this->head_;
    do {
        GraphAngle* fromAngle = span->FromAngle();
        GraphAngle* toAngle   = span->Final() ? nullptr : span->UpCast()->ToAngle();
        if (!fromAngle && !toAngle) {
            continue;
        }
        GraphAngle* baseAngle = fromAngle;
        if (fromAngle && toAngle) {
            if (!fromAngle->Insert(toAngle)) {
                return false;
            }
        } else if (!fromAngle) {
            baseAngle = toAngle;
        }
        GraphPtT *ptT = span->PtT(), *stopPtT = ptT;
        int       safetyNet = 1000;
        do {
            if (!--safetyNet) {
                return false;
            }
            GraphSpanBase* oSpan = ptT->Span();
            if (oSpan == span) {
                continue;
            }
            GraphAngle* oAngle = oSpan->FromAngle();
            if (oAngle) {
                if (!oAngle->LoopContains(baseAngle)) {
                    baseAngle->Insert(oAngle);
                }
            }
            if (!oSpan->Final()) {
                oAngle = oSpan->UpCast()->ToAngle();
                if (oAngle) {
                    if (!oAngle->LoopContains(baseAngle)) {
                        baseAngle->Insert(oAngle);
                    }
                }
            }
        } while ((ptT = ptT->Next()) != stopPtT);
        if (baseAngle->LoopCount() == 1) {
            span->SetFromAngle(nullptr);
            if (toAngle) {
                span->UpCast()->SetToAngle(nullptr);
            }
            baseAngle = nullptr;
        }
    } while (!span->Final() && (span = span->UpCast()->Next()));
    return true;
}

/**
 * @brief Restrict the Bézier controls to the requested parameter interval.
 * @param start Start of the directed interval.
 * @param end End of the directed interval.
 * @param edge Directed fragment between the selected locations.
 * @return True when the interval produced a usable fragment.
 */
bool GraphSegment::SubDivide(const GraphSpanBase* start, const GraphSpanBase* end, DCurve* edge)
    const {
    const GraphPtT& startPtT = *start->PtT();
    const GraphPtT& endPtT   = *end->PtT();

    edge->cubic_[0].Set(startPtT.pt_);
    int points = GraphVerbToPoints(verb_);
    edge->cubic_[points].Set(endPtT.pt_);
    if (verb_ == ContourPath::LINE_VERB) {
        return false;
    }
    double startT = startPtT.t_;
    double endT   = endPtT.t_;
    if ((startT == 0 || endT == 0) && (startT == 1 || endT == 1)) {
        /*
         * don't compute midpoints if we already have them
         */
        if (verb_ == ContourPath::QUAD_VERB) {
            edge->line_[1].Set(pts_[1]);
            return false;
        }
        if (verb_ == ContourPath::CONIC_VERB) {
            edge->conic_[1].Set(pts_[1]);
            edge->conic_.weight_ = weight_;
            return false;
        }

        if (startT == 0) {
            edge->cubic_[1].Set(pts_[1]);
            edge->cubic_[2].Set(pts_[2]);
            return false;
        }
        edge->cubic_[1].Set(pts_[2]);
        edge->cubic_[2].Set(pts_[1]);
        return false;
    }
    if (verb_ == ContourPath::QUAD_VERB) {
        edge->quad_[1] = DQuad::SubDivide(pts_, edge->quad_[0], edge->quad_[2], startT, endT);
    } else if (verb_ == ContourPath::CONIC_VERB) {
        edge->conic_[1] = DConic::SubDivide(
            pts_, weight_, edge->quad_[0], edge->quad_[2], startT, endT, &edge->conic_.weight_);
    } else {
        DCubic::SubDivide(pts_, edge->cubic_[0], edge->cubic_[3], startT, endT, &edge->cubic_[1]);
    }
    return true;
}

/**
 * @brief Compare intermediate positions between matching endpoints.
 * @param priorPtT Previous vertex and its parameter.
 * @param ptT Position paired with its source parameter.
 * @param prior Preceding candidate in traversal order.
 * @param spanBase Split location shared by incident intervals.
 * @param opp Corresponding geometry on the other side of the contact.
 * @return True when the intervening curve portions overlap.
 */
bool GraphSegment::TestForCoincidence(
    const GraphPtT*      priorPtT,
    const GraphPtT*      ptT,
    const GraphSpanBase* prior,
    const GraphSpanBase* spanBase,
    const GraphSegment*  opp) const {
    /*
     * average t, find mid pt
     */
    double     midT       = (prior->T() + spanBase->T()) / 2;
    FloatPoint midPt      = this->PtAtT(midT);
    bool       coincident = true;

    /*
     * if the mid pt is not near either end pt, project perpendicular through opp seg
     */
    if (!DoublePoint::ApproximatelyEqual(priorPtT->pt_, midPt) &&
        !DoublePoint::ApproximatelyEqual(ptT->pt_, midPt)) {
        if (priorPtT->Span() == ptT->Span()) {
            return false;
        }
        coincident = false;
        Intersections i;
        DCurve        curvePart;
        this->SubDivide(prior, spanBase, &curvePart);
        DoubleVector dxdy      = (*kCurveDDSlopeAtT[verb_])(curvePart, 0.5f);
        DoublePoint  partMidPt = (*kCurveDDPointAtT[verb_])(curvePart, 0.5f);
        DLine        ray       = {
            {{midPt.x_, midPt.y_}, {partMidPt.x_ + dxdy.y_, partMidPt.y_ - dxdy.x_}}
        };
        DCurve oppPart;
        opp->SubDivide(priorPtT->Span(), ptT->Span(), &oppPart);
        (*kCurveDIntersectRay[opp->Verb()])(oppPart, ray, &i);

        /*
         * measure distance and see if it's small enough to denote coincidence
         */
        for (int index = 0; index < i.Used(); ++index) {
            if (!Between(0, i[0][index], 1)) {
                continue;
            }
            DoublePoint oppPt = i.Pt(index);
            if (oppPt.ApproximatelyDEqual(midPt)) {
                /*
                 * the coincidence can occur at almost any angle
                 */
                coincident = true;
            }
        }
    }
    return coincident;
}

/**
 * @brief Find an interval that has not yet been consumed.
 * @return Borrowed graph span within the current operation.
 */
GraphSpan* GraphSegment::UndoneSpan() {
    GraphSpan*     span = &head_;
    GraphSpanBase* next;
    do {
        next = span->Next();
        if (!span->Done()) {
            return span;
        }
    } while (!next->Final() && (span = next->UpCast()));
    return nullptr;
}

/**
 * @brief Recompute the opposite winding.
 * @param start Start of the directed interval.
 * @param end End of the directed interval.
 * @return Opposite winding after crossing the directed interval.
 */
int GraphSegment::UpdateOppWinding(const GraphSpanBase* start, const GraphSpanBase* end) const {
    const GraphSpan* lesser         = start->Starter(end);
    int              oppWinding     = lesser->OppSum();
    int              oppSpanWinding = GraphSegment::OppSign(start, end);
    if (oppSpanWinding && UseInnerWinding(oppWinding - oppSpanWinding, oppWinding) &&
        oppWinding != kMaxS32) {
        oppWinding -= oppSpanWinding;
    }
    return oppWinding;
}

/**
 * @brief Recompute the opposite winding.
 * @param angle Incident direction at the junction.
 * @return Opposite winding after crossing the directed interval.
 */
int GraphSegment::UpdateOppWinding(const GraphAngle* angle) const {
    const GraphSpanBase* startSpan = angle->Start();
    const GraphSpanBase* endSpan   = angle->End();
    return UpdateOppWinding(endSpan, startSpan);
}

/**
 * @brief Propagate the opposite count against the edge direction.
 * @param angle Incident direction at the junction.
 * @return Opposite winding after crossing in reverse.
 */
int GraphSegment::UpdateOppWindingReverse(const GraphAngle* angle) const {
    const GraphSpanBase* startSpan = angle->Start();
    const GraphSpanBase* endSpan   = angle->End();
    return UpdateOppWinding(startSpan, endSpan);
}

/**
 * @brief Recompute the winding.
 * @param start Start of the directed interval.
 * @param end End of the directed interval.
 * @return Signed winding after crossing the directed interval.
 */
int GraphSegment::UpdateWinding(GraphSpanBase* start, GraphSpanBase* end) {
    GraphSpan* lesser  = start->Starter(end);
    int        winding = lesser->WindSum();
    if (winding == kMinS32) {
        winding = lesser->ComputeWindSum();
    }
    if (winding == kMinS32) {
        return winding;
    }
    int spanWinding = GraphSegment::SpanSign(start, end);
    if (winding && UseInnerWinding(winding - spanWinding, winding) && winding != kMaxS32) {
        winding -= spanWinding;
    }
    return winding;
}

/**
 * @brief Recompute the winding.
 * @param angle Incident direction at the junction.
 * @return Signed winding after crossing the directed interval.
 */
int GraphSegment::UpdateWinding(GraphAngle* angle) {
    GraphSpanBase* startSpan = angle->Start();
    GraphSpanBase* endSpan   = angle->End();
    return UpdateWinding(endSpan, startSpan);
}

/**
 * @brief Propagate the signed count against the edge direction.
 * @param angle Incident direction at the junction.
 * @return Signed winding after crossing in reverse.
 */
int GraphSegment::UpdateWindingReverse(const GraphAngle* angle) {
    GraphSpanBase* startSpan = angle->Start();
    GraphSpanBase* endSpan   = angle->End();
    return UpdateWinding(startSpan, endSpan);
}

/*
 * OPTIMIZATION: does the following also work, and is it any faster?
 * || ((outerWinding + innerWinding < 0) ^ ((outerWinding - innerWinding) < 0)))
 */

/**
 * @brief Choose which adjacent face supplies the propagated count.
 * @param outerWinding Signed count on the outer face.
 * @param innerWinding Signed count on the inner face.
 * @return True when the inner count should seed the next edge.
 */
bool GraphSegment::UseInnerWinding(int outerWinding, int innerWinding) {
    int  absOut = TAbs(outerWinding);
    int  absIn  = TAbs(innerWinding);
    bool result = absOut == absIn ? outerWinding < 0 : absOut < absIn;
    return result;
}

/**
 * @brief Read the accumulated signed crossing count.
 * @param angle Incident direction at the junction.
 * @return Accumulated signed crossing count.
 */
int GraphSegment::WindSum(const GraphAngle* angle) const {
    const GraphSpan* minSpan = angle->Start()->Starter(angle->End());
    return minSpan->WindSum();
}

}
