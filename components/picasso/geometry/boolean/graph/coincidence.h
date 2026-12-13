/**
 * @file coincidence.h
 * @brief Discovery, reconciliation and winding of coincident edge intervals.
 */

/*
 * Copyright 2013 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_COINCIDENCE_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_COINCIDENCE_H

#include "../curve/arithmetic.h"
#include "../storage.h"
#include "coincident-spans.h"
#include "span.h"

namespace XOS::Picasso::Detail::Boolean {

class GraphAngle;
class GraphContour;
class GraphSegment;
template <typename T>
class Buffer;

/**
 * @brief Extends overlap runs and combines their winding contributions.
 */
class GraphCoincidence {
public:

    /**
     * @brief Register an empty overlap registry with the current operation.
     * @param globalState Graph state shared for this operation.
     */
    GraphCoincidence(GraphGlobalState* globalState)
        : head_(nullptr), top_(nullptr), global_state_(globalState) {
        globalState->SetCoincidence(this);
    }

    /**
     * @brief Incorporate a new contribution into the current arrangement.
     * @param coinPtTStart Initial vertex of the primary overlap.
     * @param coinPtTEnd Terminal vertex of the primary overlap.
     * @param oppPtTStart Initial vertex on the opposite interval.
     * @param oppPtTEnd Terminal vertex on the opposite interval.
     */
    void
    Add(GraphPtT* coinPtTStart, GraphPtT* coinPtTEnd, GraphPtT* oppPtTStart, GraphPtT* oppPtTEnd);

    /**
     * @brief Track overlaps whose endpoints moved during alignment.
     * @return True when all displaced endpoints could be reconciled.
     */
    bool AddEndMovedSpans();

    /**
     * @brief Extend the registry with an enlarged shared interval.
     * @return True when the extended overlap was accepted.
     */
    bool AddExpanded();

    /**
     * @brief Infer additional shared intervals from known overlap pairs.
     * @param added Receives whether this pass inserted an overlap.
     * @return True when the missing overlaps could be resolved.
     */
    bool AddMissing(bool* added);

    /**
     * @brief Combine signed contributions along coincident runs.
     * @return True when all overlapping contributions could be reconciled.
     */
    bool Apply();

    /**
     * @brief Check whether the candidate is inside the represented range.
     * @param coinPtTStart Initial vertex of the primary overlap.
     * @param coinPtTEnd Terminal vertex of the primary overlap.
     * @param oppPtTStart Initial vertex on the opposite interval.
     * @param oppPtTEnd Terminal vertex on the opposite interval.
     * @return True when the supplied value lies in the represented range.
     */
    bool Contains(
        const GraphPtT* coinPtTStart,
        const GraphPtT* coinPtTEnd,
        const GraphPtT* oppPtTStart,
        const GraphPtT* oppPtTEnd) const;

    /**
     * @brief Reconcile both endpoints after overlap splitting.
     */
    void CorrectEnds();

    /**
     * @brief Grow the overlap to include adjacent matching intervals.
     * @return True when the candidate interval can grow.
     */
    bool Expand();

    /**
     * @brief Advance the endpoint of an existing shared interval.
     * @param coinPtTStart Initial vertex of the primary overlap.
     * @param coinPtTEnd Terminal vertex of the primary overlap.
     * @param oppPtTStart Initial vertex on the opposite interval.
     * @param oppPtTEnd Terminal vertex on the opposite interval.
     * @return True when an adjacent run continues the current overlap.
     */
    bool Extend(
        const GraphPtT* coinPtTStart,
        const GraphPtT* coinPtTEnd,
        const GraphPtT* oppPtTStart,
        const GraphPtT* oppPtTEnd);

    /**
     * @brief Locate the overlaps.
     * @param overlaps Shared intervals requiring further processing.
     * @return True when the overlapping intervals could be classified.
     */
    bool FindOverlaps(GraphCoincidence* overlaps) const;

    /**
     * @brief Repair references after combining adjacent split locations.
     * @param deleted Head of the detached interval chain.
     * @param kept Surviving location after the merge.
     */
    void FixUp(GraphPtT* deleted, const GraphPtT* kept);

    /**
     * @brief Read the shared state of this operation.
     * @return Borrowed shared state of this operation within this operation.
     */
    GraphGlobalState* GlobalState() {
        return global_state_;
    }

    /**
     * @brief Read the shared state of this operation.
     * @return Borrowed shared state of this operation within this operation.
     */
    const GraphGlobalState* GlobalState() const {
        return global_state_;
    }

    /**
     * @brief Test whether the geometry is empty.
     * @return True when the geometry is empty.
     */
    bool IsEmpty() const {
        return !head_ && !top_;
    }

    /**
     * @brief Record the current overlap in the associated span chain.
     * @return True when the shared interval could be marked.
     */
    bool Mark();

    /**
     * @brief Schedule an overlap for a collapse check.
     * @param test Candidate to compare with the current geometry.
     */
    void MarkCheckCollapse(GraphPtT* test);

    /**
     * @brief Test whether both control rays bound the full sweep.
     * @param coinPtTStart Initial vertex of the primary overlap.
     * @param oppPtTStart Initial vertex on the opposite interval.
     * @return True when both control rays enclose the curve.
     */
    static bool Ordered(const GraphPtT* coinPtTStart, const GraphPtT* oppPtTStart) {
        return Ordered(coinPtTStart->Segment(), oppPtTStart->Segment());
    }

    /**
     * @brief Test whether both control rays bound the full sweep.
     * @param coinSeg Primary segment of the shared run.
     * @param oppSeg Other segment of the shared run.
     * @return True when both control rays enclose the curve.
     */
    static bool Ordered(const GraphSegment* coinSeg, const GraphSegment* oppSeg);

    /**
     * @brief Detach a no-longer-needed interval from the active chain.
     * @param deleted Head of the detached interval chain.
     */
    void Release(const GraphSegment* deleted);

    /**
     * @brief Return detached interval records to the reusable pool.
     */
    void ReleaseDeleted();

private:

    /**
     * @brief Incorporate a new contribution into the current arrangement.
     * @param coinPtTStart Initial vertex of the primary overlap.
     * @param coinPtTEnd Terminal vertex of the primary overlap.
     * @param oppPtTStart Initial vertex on the opposite interval.
     * @param oppPtTEnd Terminal vertex on the opposite interval.
     */
    void Add(
        const GraphPtT* coinPtTStart,
        const GraphPtT* coinPtTEnd,
        const GraphPtT* oppPtTStart,
        const GraphPtT* oppPtTEnd) {
        this->Add(
            const_cast<GraphPtT*>(coinPtTStart),
            const_cast<GraphPtT*>(coinPtTEnd),
            const_cast<GraphPtT*>(oppPtTStart),
            const_cast<GraphPtT*>(oppPtTEnd));
    }

    /**
     * @brief Track overlaps whose endpoints moved during alignment.
     * @param base Reference crossing used to classify subsequent hits.
     * @param testSpan Candidate interval on the other curve.
     * @return True when all displaced endpoints could be reconciled.
     */
    bool AddEndMovedSpans(const GraphSpan* base, const GraphSpanBase* testSpan);

    /**
     * @brief Track overlaps whose endpoints moved during alignment.
     * @param ptT Position paired with its source parameter.
     * @return True when all displaced endpoints could be reconciled.
     */
    bool AddEndMovedSpans(const GraphPtT* ptT);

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
    bool AddIfMissing(
        const GraphPtT* over1s,
        const GraphPtT* over2s,
        double          tStart,
        double          tEnd,
        GraphSegment*   coinSeg,
        GraphSegment*   oppSeg,
        bool*           added);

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
    bool AddOrOverlap(
        GraphSegment* coinSeg,
        GraphSegment* oppSeg,
        double        coinTs,
        double        coinTe,
        double        oppTs,
        double        oppTe,
        bool*         added);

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
    bool AddOverlap(
        const GraphSegment* seg1,
        const GraphSegment* seg1o,
        const GraphSegment* seg2,
        const GraphSegment* seg2o,
        const GraphPtT*     overS,
        const GraphPtT*     overE);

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
    bool CheckOverlap(
        CoincidentSpans*          check,
        const GraphSegment*       coinSeg,
        const GraphSegment*       oppSeg,
        double                    coinTs,
        double                    coinTe,
        double                    oppTs,
        double                    oppTe,
        Buffer<CoincidentSpans*>* overlaps) const;

    /**
     * @brief Check whether the candidate is inside the represented range.
     * @param seg Source segment currently being classified.
     * @param opp Corresponding geometry on the other side of the contact.
     * @param oppT Normalized parameter on the opposite curve.
     * @return True when the supplied value lies in the represented range.
     */
    bool Contains(const GraphSegment* seg, const GraphSegment* opp, double oppT) const;

    /**
     * @brief Check whether the candidate is inside the represented range.
     * @param coin Shared run under examination.
     * @param seg Source segment currently being classified.
     * @param opp Corresponding geometry on the other side of the contact.
     * @param oppT Normalized parameter on the opposite curve.
     * @return True when the supplied value lies in the represented range.
     */
    bool Contains(
        const CoincidentSpans* coin,
        const GraphSegment*    seg,
        const GraphSegment*    opp,
        double                 oppT) const;

    /**
     * @brief Repair references after combining adjacent split locations.
     * @param headPtr Receives the updated chain head.
     * @param deleted Head of the detached interval chain.
     * @param kept Surviving location after the merge.
     */
    void FixUp(CoincidentSpans** headPtr, GraphPtT* deleted, const GraphPtT* kept);

    /**
     * @brief Schedule an overlap for a collapse check.
     * @param headPtr Receives the updated chain head.
     * @param test Candidate to compare with the current geometry.
     */
    void MarkCheckCollapse(CoincidentSpans** headPtr, GraphPtT* test);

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
    bool Overlap(
        const GraphPtT* coin1s,
        const GraphPtT* coin1e,
        const GraphPtT* coin2s,
        const GraphPtT* coin2e,
        double*         overS,
        double*         overE) const;

    /**
     * @brief Detach a no-longer-needed interval from the active chain.
     * @param headPtr Receives the updated chain head.
     * @param remove Candidate to unlink from the active chain.
     * @return True when the interval was detached.
     */
    bool Release(CoincidentSpans** headPtr, CoincidentSpans* remove);

    /**
     * @brief Return detached interval records to the reusable pool.
     * @param headPtr Receives the updated chain head.
     */
    void ReleaseDeleted(CoincidentSpans** headPtr);

    /**
     * @brief Reestablish the first live interval after removal.
     */
    void RestoreHead();

    /**
     * @brief Compute the parameter limits of the current fragment.
     * @param overS Start of the common interval.
     * @param t Normalized curve parameter.
     * @param coinSeg Primary segment of the shared run.
     * @return Limits of the current parameter interval.
     */
    static double TRange(const GraphPtT* overS, double t, const GraphSegment* coinSeg);

    /**
     * @brief First node in traversal order.
     */
    CoincidentSpans* head_;

    /**
     * @brief Head of the temporarily detached overlap chain during a reconciliation pass.
     */
    CoincidentSpans* top_;

    /**
     * @brief Operation-local graph context shared across all contours.
     */
    GraphGlobalState* global_state_;
};

}

#endif
