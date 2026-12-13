/**
 * @file span-base.h
 * @brief Incident angles and coincidence state shared by ordinary and final spans.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_SPAN_BASE_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_SPAN_BASE_H

#include "point-parameter.h"

namespace XOS::Picasso::Detail::Boolean {

class GraphAngle;
class GraphCoincidence;
class GraphContour;
class GraphSegment;
class GraphSpan;
class GraphSpanBase;

/**
 * @brief A split location on a segment, including the terminal location at one.
 */
class GraphSpanBase {
public:

    /**
     * @brief Describes whether a coincident interval still has two distinct ends.
     */
    enum class Collapsed {
        /**
         * @brief Leave the optional state unset.
         */
        STATE_NO,

        /**
         * @brief The interval has collapsed.
         */
        STATE_YES,

        /**
         * @brief The collapse test could not be resolved.
         */
        STATE_ERROR,
    };

    /**
     * @brief Link the corresponding split location on the opposite segment.
     * @param opp Corresponding geometry on the other side of the contact.
     * @return True when the two incident locations were connected.
     */
    bool AddOpp(GraphSpanBase* opp);

    /**
     * @brief Increment the span adds.
     */
    void BumpSpanAdds() {
        ++span_adds_;
    }

    /**
     * @brief Check whether traversal has already followed this branch.
     * @return True when this branch was already scheduled.
     */
    bool Chased() const {
        return chased_;
    }

    /**
     * @brief Detect overlaps shortened to a single point by alignment.
     */
    void CheckForCollapsedCoincidence();

    /**
     * @brief Follow the next coincident endpoint in the vertex ring.
     * @return Borrowed graph span base within the current operation.
     */
    const GraphSpanBase* CoinEnd() const {
        return coin_end_;
    }

    /**
     * @brief Detect a fragment whose controls have coalesced.
     * @param s First scalar operand.
     * @param e Second scalar operand.
     * @return Collapse status, including an error for an inconsistent interval.
     */
    Collapsed CheckCollapse(double s, double e) const;

    /**
     * @brief Check whether the candidate is inside the represented range.
     * @param span Split interval under consideration.
     * @return True when the supplied value lies in the represented range.
     */
    bool Contains(const GraphSpanBase* span) const;

    /**
     * @brief Check whether the candidate is inside the represented range.
     * @param segment Source edge containing the interval.
     * @return Borrowed graph point parameter within the current operation.
     */
    const GraphPtT* Contains(const GraphSegment* segment) const;

    /**
     * @brief Search the shared endpoint ring for a matching split.
     * @param coin Shared run under examination.
     * @return True when the requested vertex occurs in the endpoint ring.
     */
    bool ContainsCoinEnd(const GraphSpanBase* coin) const {
        const GraphSpanBase* next = this;
        while ((next = next->coin_end_) != this) {
            if (next == coin) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Search the shared endpoint ring for a matching split.
     * @param segment Source edge containing the interval.
     * @return True when the requested vertex occurs in the endpoint ring.
     */
    bool ContainsCoinEnd(const GraphSegment* segment) const;

    /**
     * @brief Read the owning contour.
     * @return Borrowed owning contour within this operation.
     */
    GraphContour* Contour() const;

    /**
     * @brief Read the shared state of this operation.
     * @return Borrowed shared state of this operation within this operation.
     */
    GraphGlobalState* GlobalState() const;

    /**
     * @brief Check whether the vertex has been detached from the live ring.
     * @return True when the vertex was detached.
     */
    bool Deleted() const {
        return pt_t_.Deleted();
    }

    /**
     * @brief Test whether this split is the terminal location at parameter one.
     * @return True when the split is the last location on its segment.
     */
    bool Final() const {
        return pt_t_.t_ == 1;
    }

    /**
     * @brief Read the backward incidence at the junction.
     * @return Borrowed backward incidence at the junction within this operation.
     */
    GraphAngle* FromAngle() const {
        return from_angle_;
    }

    /**
     * @brief Initialize the shared split location and its source parameter.
     * @param segment Source edge containing the interval.
     * @param prev Predecessor in traversal order.
     * @param t Normalized curve parameter.
     * @param pt Candidate position in path coordinates.
     */
    void InitBase(GraphSegment* segment, GraphSpan* prev, double t, const FloatPoint& pt);

    /*
     * Please keep this in sync with debugInsertCoinEnd()
     */

    /**
     * @brief Insert the coincident end.
     * @param coin Shared run under examination.
     */
    void InsertCoinEnd(GraphSpanBase* coin) {
        if (ContainsCoinEnd(coin)) {
            return;
        }

        GraphSpanBase* coinNext = coin->coin_end_;
        coin->coin_end_         = this->coin_end_;
        this->coin_end_         = coinNext;
    }

    /**
     * @brief Combine compatible entries while preserving their incident links.
     * @param span Split interval under consideration.
     */
    void Merge(GraphSpan* span);

    /**
     * @brief Reconcile matching split locations around a vertex.
     * @param opp Corresponding geometry on the other side of the contact.
     * @return True when matching entries could be reconciled.
     */
    bool MergeMatches(GraphSpanBase* opp);

    /**
     * @brief Read the previous link in traversal order.
     * @return Borrowed previous link in traversal order within this operation.
     */
    const GraphSpan* Prev() const {
        return prev_;
    }

    /**
     * @brief Read the previous link in traversal order.
     * @return Borrowed previous link in traversal order within this operation.
     */
    GraphSpan* Prev() {
        return prev_;
    }

    /**
     * @brief Read the position in path coordinates.
     * @return Borrowed position in path coordinates within this operation.
     */
    const FloatPoint& Pt() const {
        return pt_t_.pt_;
    }

    /**
     * @brief Read the vertex and its source parameter.
     * @return Borrowed vertex and its source parameter within this operation.
     */
    const GraphPtT* PtT() const {
        return &pt_t_;
    }

    /**
     * @brief Read the vertex and its source parameter.
     * @return Borrowed vertex and its source parameter within this operation.
     */
    GraphPtT* PtT() {
        return &pt_t_;
    }

    /**
     * @brief Read the source edge.
     * @return Borrowed source edge within this operation.
     */
    GraphSegment* Segment() const {
        return segment_;
    }

    /**
     * @brief Record the endpoint alignment state.
     */
    void SetAligned() {
        aligned_ = true;
    }

    /**
     * @brief Record the chased flag.
     * @param chased Whether this continuation was already visited.
     */
    void SetChased(bool chased) {
        chased_ = chased;
    }

    /**
     * @brief Record the backward incidence at the junction.
     * @param angle Incident direction at the junction.
     */
    void SetFromAngle(GraphAngle* angle) {
        from_angle_ = angle;
    }

    /**
     * @brief Record the previous link in traversal order.
     * @param prev Predecessor in traversal order.
     */
    void SetPrev(GraphSpan* prev) {
        prev_ = prev;
    }

    /**
     * @brief Determine whether the junction admits a single continuation.
     * @return True when the continuation is unambiguous.
     */
    bool Simple() const {
        return pt_t_.Next()->Next() == &pt_t_;
    }

    /**
     * @brief Read the number of split locations added during refinement.
     * @return Number of split locations added during refinement.
     */
    int SpanAddsCount() const {
        return span_adds_;
    }

    /**
     * @brief Select the lower-parameter span for a directed edge.
     * @param end End of the directed interval.
     * @return Borrowed graph span within the current operation.
     */
    const GraphSpan* Starter(const GraphSpanBase* end) const {
        const GraphSpanBase* result = T() < end->T() ? this : end;
        return result->UpCast();
    }

    /**
     * @brief Select the lower-parameter span for a directed edge.
     * @param end End of the directed interval.
     * @return Borrowed graph span within the current operation.
     */
    GraphSpan* Starter(GraphSpanBase* end) {
        GraphSpanBase* result = T() < end->T() ? this : end;
        return result->UpCast();
    }

    /**
     * @brief Select the lower-parameter span for a directed edge.
     * @param endPtr End location updated as traversal advances.
     * @return Borrowed graph span within the current operation.
     */
    GraphSpan* Starter(GraphSpanBase** endPtr) {
        GraphSpanBase* end = *endPtr;

        GraphSpanBase* result;
        if (T() < end->T()) {
            result = this;
        } else {
            result  = end;
            *endPtr = this;
        }
        return result->UpCast();
    }

    /**
     * @brief Determine the direction of traversal in parameter space.
     * @param end End of the directed interval.
     * @return Positive one for forward traversal or negative one for reverse.
     */
    int Step(const GraphSpanBase* end) const {
        return T() < end->T() ? 1 : -1;
    }

    /**
     * @brief Read the location along the source segment.
     * @return Parameter on the original segment.
     */
    double T() const {
        return pt_t_.t_;
    }

    /**
     * @brief Check whether incident positions still need reconciliation.
     */
    void Unaligned() {
        aligned_ = false;
    }

    /**
     * @brief Access the nonterminal interval beginning at this location.
     * @return Borrowed graph span within the current operation.
     */
    GraphSpan* UpCast() {
        return (GraphSpan*)this;
    }

    /**
     * @brief Access the nonterminal interval beginning at this location.
     * @return Borrowed graph span within the current operation.
     */
    const GraphSpan* UpCast() const {
        return (const GraphSpan*)this;
    }

    /**
     * @brief Test whether the split location owns a following interval.
     * @return Borrowed graph span within the current operation.
     */
    GraphSpan* UpCastable() {
        return Final() ? nullptr : UpCast();
    }

    /**
     * @brief Test whether the split location owns a following interval.
     * @return Borrowed graph span within the current operation.
     */
    const GraphSpan* UpCastable() const {
        return Final() ? nullptr : UpCast();
    }

private:

    /*
     * no direct access to internals to avoid treating a span base as a span
     */
protected:

    /*
     * list of points and t values associated with the start of this span
     */

    /**
     * @brief Vertex and corresponding source parameter.
     */
    GraphPtT pt_t_;

    /*
     * segment that contains this span
     */

    /**
     * @brief Source edge containing this split location.
     */
    GraphSegment* segment_;

    /*
     * linked list of coincident spans that end here (may point to itself)
     */

    /**
     * @brief Next endpoint in the ring of overlapping intervals.
     */
    GraphSpanBase* coin_end_;

    /*
     * points to next angle from span start to end
     */

    /**
     * @brief Directed incidence leaving toward lower parameter values.
     */
    GraphAngle* from_angle_;

    /*
     * previous intersection point
     */

    /**
     * @brief Predecessor in traversal order.
     */
    GraphSpan* prev_;

    /*
     * number of times intersections have been added to span
     */

    /**
     * @brief Number of intervals introduced by contact refinement.
     */
    int span_adds_;

    /**
     * @brief Whether nearby coordinates have been reconciled.
     */
    bool aligned_;

    /*
     * set after span has been added to chase array
     */

    /**
     * @brief Whether this branch has already been queued for continuation.
     */
    bool chased_;

    /*
     * number of pt/t pairs added
     * set when span was merged with another span
     */
};

}

#endif
