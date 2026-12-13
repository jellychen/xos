/**
 * @file subdivision.h
 * @brief Refine overlapping parameter intervals into paired curve contacts.
 */

/*
 * Copyright 2014 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_INTERSECTION_SUBDIVISION_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_INTERSECTION_SUBDIVISION_H

#include "../curve/arithmetic.h"
#include "../curve/point.h"
#include "../curve/rect.h"
#include "../storage.h"
#include "contact.h"
#include "parameter-curve.h"
#include "parameter-span.h"

namespace XOS::Picasso::Detail::Boolean {

class Intersections;
class TSect;
class TSpan;
struct DLine;

/**
 * @brief Maintains the surviving intervals and recycled nodes for one side of a curve pair.
 */
class TSect {
public:

    /**
     * @brief Seed subdivision with the complete unit interval.
     * @param c Control geometry in path coordinates.
     */
    TSect(const TCurve& c);

    /**
     * @brief Refine a bracket on the curve by successive bisection.
     * @param sect1 Active intervals of the first curve.
     * @param sect2 Subdivision intervals of the second curve.
     * @param intersections Destination for matching parameters and coordinates.
     */
    static void BinarySearch(TSect* sect1, TSect* sect2, Intersections* intersections);

    /**
     * @brief Check for a surviving candidate on the other curve.
     * @param span Split interval under consideration.
     * @return True when an opposite interval still overlaps these bounds.
     */
    bool HasBounded(const TSpan* span) const;

private:

    /**
     * @brief Flags used to classify tsect state.
     */
    enum {
        /**
         * @brief Zero s1 set for endpoint classification.
         */
        ZERO_S1_SET = 1,

        /**
         * @brief One s1 set for endpoint classification.
         */
        ONE_S1_SET = 2,

        /**
         * @brief Zero s2 set for endpoint classification.
         */
        ZERO_S2_SET = 4,

        /**
         * @brief One s2 set for endpoint classification.
         */
        ONE_S2_SET = 8
    };

    /**
     * @brief Include the following interval in the current run.
     * @param prior Preceding candidate in traversal order.
     * @return Borrowed tspan within the current operation.
     */
    TSpan* AddFollowing(TSpan* prior);

    /**
     * @brief Register a contact confirmed by a perpendicular projection.
     * @param span Split interval under consideration.
     * @param t Normalized curve parameter.
     */
    void AddForPerp(TSpan* span, double t);

    /**
     * @brief Allocate or recycle a subdivision interval.
     * @return Borrowed tspan within the current operation.
     */
    TSpan* AddOne();

    /**
     * @brief Register a split at the candidate parameter.
     * @param span Split interval under consideration.
     * @param t Normalized curve parameter.
     * @return Borrowed tspan within the current operation.
     */
    TSpan* AddSplitAt(TSpan* span, double t) {
        TSpan* result = this->AddOne();

        result->SplitAt(span, t, &heap_);
        result->InitBounds(curve_);
        span->InitBounds(curve_);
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
    bool BinarySearchCoin(
        TSect*  sect2,
        double  tStart,
        double  tStep,
        double* resultT,
        double* oppT,
        TSpan** oppFirst);

    /**
     * @brief Read the longer side of the curve bounds.
     * @return Borrowed longer side of the curve bounds within this operation.
     */
    TSpan* BoundsMax();

    /**
     * @brief Compare matching intervals for persistent contact.
     * @param sect2 Subdivision intervals of the second curve.
     * @return True when the intermediate controls agree along the candidate run.
     */
    bool CoincidentCheck(TSect* sect2);

    /**
     * @brief Record an overlap established by matching endpoints.
     * @param sect2 Subdivision intervals of the second curve.
     * @param start1s Initial vertex of the starting interval.
     * @param start1e Terminal vertex of the starting interval.
     */
    void CoincidentForce(TSect* sect2, double start1s, double start1e);

    /**
     * @brief Check whether a shared interval covers the requested parameter.
     * @param t Normalized curve parameter.
     * @return True when the parameter belongs to the shared range.
     */
    bool CoincidentHasT(double t);

    /**
     * @brief Detect a fragment whose controls have coalesced.
     * @return Collapse status, including an error for an inconsistent interval.
     */
    int CheckCollapse() const;

    /**
     * @brief Calculate the perpendiculars.
     * @param sect2 Subdivision intervals of the second curve.
     * @param first First candidate in traversal order.
     * @param last Final candidate in traversal order.
     */
    void ComputePerpendiculars(TSect* sect2, TSpan* first, TSpan* last);

    /**
     * @brief Count adjacent surviving intervals before the first gap.
     * @param first First candidate in traversal order.
     * @param lastPtr Receives the final node in the chain.
     * @return Length of the contiguous run.
     */
    int CountConsecutiveSpans(TSpan* first, TSpan** lastPtr) const;

    /**
     * @brief Recycle intervals with no remaining opposite candidates.
     * @return True when the remaining chain is usable for further refinement.
     */
    bool DeleteEmptySpans();

    /**
     * @brief Compare endpoints before specializing a degenerate curve.
     * @param sect1 Active intervals of the first curve.
     * @param sect2 Subdivision intervals of the second curve.
     * @param intersections Destination for matching parameters and coordinates.
     * @return Endpoint equality classification.
     */
    static int EndsEqual(const TSect* sect1, const TSect* sect2, Intersections* intersections);

    /**
     * @brief Transfer confirmed overlaps out of the refinement queue.
     * @param sect2 Subdivision intervals of the second curve.
     * @param first First candidate in traversal order.
     * @param last Final candidate in traversal order.
     * @param result Destination for the selected candidate.
     * @return True when the overlap can be isolated from the remaining intervals.
     */
    bool ExtractCoincident(TSect* sect2, TSpan* first, TSpan* last, TSpan** result);

    /**
     * @brief Locate the coincident run.
     * @param first First candidate in traversal order.
     * @param lastPtr Receives the final node in the chain.
     * @return Borrowed tspan within the current operation.
     */
    TSpan* FindCoincidentRun(TSpan* first, TSpan** lastPtr);

    /**
     * @brief Test for a nonempty overlap before further refinement.
     * @param span Split interval under consideration.
     * @param opp Corresponding geometry on the other side of the contact.
     * @param oppSpan Interval on the opposite segment.
     * @param oppResult Corresponding result on the other operand.
     * @return Number of accepted contacts.
     */
    int Intersects(TSpan* span, TSect* opp, TSpan* oppSpan, int* oppResult);

    /**
     * @brief Classify the crossing of the two directed lines.
     * @param span Split interval under consideration.
     * @param opp Corresponding geometry on the other side of the contact.
     * @param oppSpan Interval on the opposite segment.
     * @param i Receives positions and matching curve parameters.
     * @return Number of accepted contacts.
     */
    int LinesIntersect(TSpan* span, TSect* opp, TSpan* oppSpan, Intersections* i);

    /**
     * @brief Remove references to a detached split location.
     * @param span Split interval under consideration.
     * @return True when the retired interval could be unlinked.
     */
    bool MarkSpanGone(TSpan* span);

    /**
     * @brief Determine orientation from the order of paired contacts.
     * @param t Normalized curve parameter.
     * @param sect2 Subdivision intervals of the second curve.
     * @param t2 Second curve parameter.
     * @return True when the paired intervals have consistent directions.
     */
    bool MatchedDirection(double t, const TSect* sect2, double t2) const;

    /**
     * @brief Verify the direction inferred from matching endpoint projections.
     * @param t Normalized curve parameter.
     * @param sect2 Subdivision intervals of the second curve.
     * @param t2 Second curve parameter.
     * @param calcMatched Whether a matching direction has already been established.
     * @param oppMatched Matching location on the opposite curve.
     */
    void MatchedDirCheck(
        double       t,
        const TSect* sect2,
        double       t2,
        bool*        calcMatched,
        bool*        oppMatched) const;

    /**
     * @brief Coalesce duplicate ranges in the overlap registry.
     * @param sect2 Subdivision intervals of the second curve.
     */
    void MergeCoincidence(TSect* sect2);

    /**
     * @brief Locate the final control in the current curve representation.
     * @return Borrowed last control index within this operation.
     */
    const DoublePoint& PointLast() const {
        return curve_[curve_.PointLast()];
    }

    /**
     * @brief Read the previous link in traversal order.
     * @param span Split interval under consideration.
     * @return Borrowed previous link in traversal order within this operation.
     */
    TSpan* Prev(TSpan* span) const;

    /**
     * @brief Reject pairs separated by the perpendicular projection test.
     * @param opp Corresponding geometry on the other side of the contact.
     * @return True when projection excludes the candidate.
     */
    bool RemoveByPerpendicular(TSect* opp);

    /**
     * @brief Recheck collapsed fragments after recovering discarded candidates.
     */
    void RecoverCheckCollapse();

    /**
     * @brief Move confirmed overlaps out of the refinement list.
     * @param span Split interval under consideration.
     * @param isBetween Whether the candidate lies between the endpoints.
     * @return True when the shared interval could be detached.
     */
    bool RemoveCoincident(TSpan* span, bool isBetween);

    /**
     * @brief Retain the selected candidate and eliminate its alternatives.
     * @param keep Interval to retain while discarding alternatives.
     * @param span Split interval under consideration.
     * @param opp Corresponding geometry on the other side of the contact.
     */
    void RemoveAllBut(const TSpan* keep, TSpan* span, TSect* opp);

    /**
     * @brief Remove the incident interval.
     * @param span Split interval under consideration.
     * @return True when the interval could be detached.
     */
    bool RemoveSpan(TSpan* span);

    /**
     * @brief Remove the span range.
     * @param first First candidate in traversal order.
     * @param last Final candidate in traversal order.
     */
    void RemoveSpanRange(TSpan* first, TSpan* last);

    /**
     * @brief Remove the spans.
     * @param span Split interval under consideration.
     * @param opp Corresponding geometry on the other side of the contact.
     * @return True when the range was pruned successfully.
     */
    bool RemoveSpans(TSpan* span, TSect* opp);

    /**
     * @brief Test whether pruning excluded an original endpoint.
     * @param span Split interval under consideration.
     */
    void RemovedEndCheck(TSpan* span);

    /**
     * @brief Reset the removed ends.
     */
    void ResetRemovedEnds() {
        removed_start_t_ = removed_end_t_ = false;
    }

    /**
     * @brief Locate the interval containing the requested parameter.
     * @param t Normalized curve parameter.
     * @param priorSpan Interval preceding the current location.
     * @return Borrowed tspan within the current operation.
     */
    TSpan* SpanAtT(double t, TSpan** priorSpan);

    /**
     * @brief Read the last node in traversal order.
     * @return Borrowed last node in traversal order within this operation.
     */
    TSpan* Tail();

    /**
     * @brief Prune parameter intervals whose hulls cannot meet.
     * @param span Split interval under consideration.
     * @param opp Corresponding geometry on the other side of the contact.
     * @return True when the range was successfully refined.
     */
    bool Trim(TSpan* span, TSect* opp);

    /**
     * @brief Detach a split interval while retaining neighboring links.
     * @param span Split interval under consideration.
     * @return True when the remaining intervals form a consistent chain.
     */
    bool UnlinkSpan(TSpan* span);

    /**
     * @brief Refresh the surviving interval pairs after subdivision.
     * @param first First candidate in traversal order.
     * @param last Final candidate in traversal order.
     * @param oppFirst Whether the opposite segment precedes the primary one.
     * @return True when the surviving interval pairs were updated.
     */
    bool UpdateBounded(TSpan* first, TSpan* last, TSpan* oppFirst);

    /**
     * @brief Parametric geometry used by the current solver.
     */
    const TCurve& curve_;

    /**
     * @brief Scratch allocator with operation lifetime.
     */
    LocalArena<1024> heap_;

    /**
     * @brief First node in traversal order.
     */
    TSpan* head_;

    /**
     * @brief Coincident intervals associated with this fragment.
     */
    TSpan* coincident_;

    /**
     * @brief Detached nodes available for reuse.
     */
    TSpan* deleted_;

    /**
     * @brief Number of intervals still participating in contact isolation.
     */
    int active_count_;

    /**
     * @brief Lower parameter removed during interval pruning.
     */
    bool removed_start_t_;

    /**
     * @brief Upper parameter removed during interval pruning.
     */
    bool removed_end_t_;

    /**
     * @brief Whether interval refinement stopped making progress.
     */
    bool hung_;
    friend class TSpan;
};

}

#endif
