/**
 * @file coincident-spans.h
 * @brief Coincident parameter intervals on two segments.
 */

/*
 * Copyright 2013 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_COINCIDENT_SPANS_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_COINCIDENT_SPANS_H

#include "span.h"

namespace XOS::Picasso::Detail::Boolean {

class GraphAngle;
class GraphContour;
class GraphSegment;
template <typename T>
class Buffer;

/**
 * @brief Pairs the endpoints of an overlap on two contributing segments.
 */
class CoincidentSpans {
public:

    /**
     * @brief Access the terminal vertex on the primary overlap interval.
     * @return Borrowed graph point parameter within the current operation.
     */
    const GraphPtT* CoinPtTEnd() const;

    /**
     * @brief Access the initial vertex on the primary overlap interval.
     * @return Borrowed graph point parameter within the current operation.
     */
    const GraphPtT* CoinPtTStart() const;

    /*
     * These return non-const pointers so that, as copies, they can be added
     * to a new span pair
     */

    /**
     * @brief Access the terminal vertex on the primary overlap interval for adjustment.
     * @return Borrowed graph point parameter within the current operation.
     */
    GraphPtT* CoinPtTEndWritable() const {
        return const_cast<GraphPtT*>(coin_pt_t_end_);
    }

    /**
     * @brief Access the initial vertex on the primary overlap interval for adjustment.
     * @return Borrowed graph point parameter within the current operation.
     */
    GraphPtT* CoinPtTStartWritable() const {
        return const_cast<GraphPtT*>(coin_pt_t_start_);
    }

    /**
     * @brief Detect a fragment whose controls have coalesced.
     * @param test Candidate to compare with the current geometry.
     * @return True when the fragment has no remaining geometric extent.
     */
    bool CheckCollapse(const GraphPtT* test) const;

    /**
     * @brief Check whether the candidate is inside the represented range.
     * @param s First scalar operand.
     * @param e Second scalar operand.
     * @return True when the supplied value lies in the represented range.
     */
    bool Contains(const GraphPtT* s, const GraphPtT* e) const;

    /**
     * @brief Reconcile both endpoints after overlap splitting.
     */
    void CorrectEnds();

    /**
     * @brief Align one end of a shared run with its matching vertex.
     * @param getEnd Whether to select the terminal endpoint.
     * @param setEnd Whether to adjust the terminal vertex.
     */
    void CorrectOneEnd(
        const GraphPtT* (CoincidentSpans::*getEnd)() const,
        void (CoincidentSpans::*setEnd)(const GraphPtT* ptT));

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
     * @brief Check whether the paired edges run in opposite directions.
     * @return True when the two parameter directions disagree.
     */
    bool Flipped() const {
        return opp_pt_t_start_->t_ > opp_pt_t_end_->t_;
    }

    /**
     * @brief Initialize the state required before the first traversal.
     */
    void Init() {
        ZeroBytes(this, sizeof(*this));
    }

    /**
     * @brief Read the next link in traversal order.
     * @return Borrowed next link in traversal order within this operation.
     */
    CoincidentSpans* Next() {
        return next_;
    }

    /**
     * @brief Read the next link in traversal order.
     * @return Borrowed next link in traversal order within this operation.
     */
    const CoincidentSpans* Next() const {
        return next_;
    }

    /**
     * @brief Access the successor link for list rewiring.
     * @return Borrowed coincident spans within the current operation.
     */
    CoincidentSpans** NextPtr() {
        return &next_;
    }

    /**
     * @brief Access the initial vertex on the opposite overlap interval.
     * @return Borrowed graph point parameter within the current operation.
     */
    const GraphPtT* OppPtTStart() const;

    /**
     * @brief Access the terminal vertex on the opposite overlap interval.
     * @return Borrowed graph point parameter within the current operation.
     */
    const GraphPtT* OppPtTEnd() const;

    /*
     * These return non-const pointers so that, as copies, they can be added
     * to a new span pair
     */

    /**
     * @brief Access the initial vertex on the opposite overlap interval for adjustment.
     * @return Borrowed graph point parameter within the current operation.
     */
    GraphPtT* OppPtTStartWritable() const {
        return const_cast<GraphPtT*>(opp_pt_t_start_);
    }

    /**
     * @brief Access the terminal vertex on the opposite overlap interval for adjustment.
     * @return Borrowed graph point parameter within the current operation.
     */
    GraphPtT* OppPtTEndWritable() const {
        return const_cast<GraphPtT*>(opp_pt_t_end_);
    }

    /**
     * @brief Test whether both control rays bound the full sweep.
     * @param result Destination for the selected candidate.
     * @return True when both control rays enclose the curve.
     */
    bool Ordered(bool* result) const;

    /**
     * @brief Replace the stored geometry with the supplied components.
     * @param next Successor in traversal order.
     * @param coinPtTStart Initial vertex of the primary overlap.
     * @param coinPtTEnd Terminal vertex of the primary overlap.
     * @param oppPtTStart Initial vertex on the opposite interval.
     * @param oppPtTEnd Terminal vertex on the opposite interval.
     */
    void Set(
        CoincidentSpans* next,
        const GraphPtT*  coinPtTStart,
        const GraphPtT*  coinPtTEnd,
        const GraphPtT*  oppPtTStart,
        const GraphPtT*  oppPtTEnd);

    /**
     * @brief Update the terminal vertex on the primary overlap interval.
     * @param ptT Position paired with its source parameter.
     */
    void SetCoinPtTEnd(const GraphPtT* ptT) {
        coin_pt_t_end_ = ptT;
        ptT->SetCoincident();
    }

    /**
     * @brief Update the initial vertex on the primary overlap interval.
     * @param ptT Position paired with its source parameter.
     */
    void SetCoinPtTStart(const GraphPtT* ptT) {
        coin_pt_t_start_ = ptT;
        ptT->SetCoincident();
    }

    /**
     * @brief Record the ends.
     * @param coinPtTEnd Terminal vertex of the primary overlap.
     * @param oppPtTEnd Terminal vertex on the opposite interval.
     */
    void SetEnds(const GraphPtT* coinPtTEnd, const GraphPtT* oppPtTEnd) {
        this->SetCoinPtTEnd(coinPtTEnd);
        this->SetOppPtTEnd(oppPtTEnd);
    }

    /**
     * @brief Update the terminal vertex on the opposite overlap interval.
     * @param ptT Position paired with its source parameter.
     */
    void SetOppPtTEnd(const GraphPtT* ptT) {
        opp_pt_t_end_ = ptT;
        ptT->SetCoincident();
    }

    /**
     * @brief Update the initial vertex on the opposite overlap interval.
     * @param ptT Position paired with its source parameter.
     */
    void SetOppPtTStart(const GraphPtT* ptT) {
        opp_pt_t_start_ = ptT;
        ptT->SetCoincident();
    }

    /**
     * @brief Record the starts.
     * @param coinPtTStart Initial vertex of the primary overlap.
     * @param oppPtTStart Initial vertex on the opposite interval.
     */
    void SetStarts(const GraphPtT* coinPtTStart, const GraphPtT* oppPtTStart) {
        this->SetCoinPtTStart(coinPtTStart);
        this->SetOppPtTStart(oppPtTStart);
    }

    /**
     * @brief Record the next link in traversal order.
     * @param next Successor in traversal order.
     */
    void SetNext(CoincidentSpans* next) {
        next_ = next;
    }

private:

    /**
     * @brief Successor in traversal order.
     */
    CoincidentSpans* next_;

    /**
     * @brief First vertex of the overlap on the primary segment.
     */
    const GraphPtT* coin_pt_t_start_;

    /**
     * @brief Last vertex of the overlap on the primary segment.
     */
    const GraphPtT* coin_pt_t_end_;

    /**
     * @brief Corresponding first vertex on the opposite segment.
     */
    const GraphPtT* opp_pt_t_start_;

    /**
     * @brief Corresponding last vertex on the opposite segment.
     */
    const GraphPtT* opp_pt_t_end_;
};

}

#endif
