/**
 * @file span.h
 * @brief Split locations, vertex rings and propagation of winding counts.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_SPAN_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_SPAN_H

#include "../curve/arithmetic.h"
#include "../storage.h"
#include "point-parameter.h"
#include "span-base.h"

namespace XOS::Picasso::Detail::Boolean {

class GraphAngle;
class GraphCoincidence;
class GraphContour;
class GraphSegment;
class GraphSpan;
class GraphSpanBase;

/*
 * subset of op span used by terminal span (when t is equal to one)
 */

/**
 * @brief Tracks the winding contributions between successive split locations.
 */
class GraphSpan : public GraphSpanBase {
public:

    /**
     * @brief Check whether the overlap is already registered.
     * @return True when an existing record covers the interval.
     */
    bool AlreadyAdded() const {
        if (already_added_) {
            return true;
        }
        return false;
    }

    /**
     * @brief Clear the coincident.
     * @return True when the overlap could be detached.
     */
    bool ClearCoincident() {
        if (coincident_ == this) {
            return false;
        }
        coincident_ = this;
        return true;
    }

    /**
     * @brief Accumulate signed contributions on the selected side.
     * @return Accumulated winding count across the incident angles.
     */
    int ComputeWindSum();

    /**
     * @brief Look for the requested shared portion in the overlap registry.
     * @param segment Source edge containing the interval.
     * @return True when the current records include the requested overlap.
     */
    bool ContainsCoincidence(const GraphSegment* segment) const;

    /**
     * @brief Look for the requested shared portion in the overlap registry.
     * @param coin Shared run under examination.
     * @return True when the current records include the requested overlap.
     */
    bool ContainsCoincidence(const GraphSpan* coin) const {
        const GraphSpan* next = this;
        while ((next = next->coincident_) != this) {
            if (next == coin) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Read the completion flag for boundary traversal.
     * @return True when no further traversal is required.
     */
    bool Done() const {
        return done_;
    }

    /**
     * @brief Initialize the state required before the first traversal.
     * @param segment Source edge containing the interval.
     * @param prev Predecessor in traversal order.
     * @param t Normalized curve parameter.
     * @param pt Candidate position in path coordinates.
     */
    void Init(GraphSegment* segment, GraphSpan* prev, double t, const FloatPoint& pt);

    /**
     * @brief Insert the registry of overlapping intervals.
     * @param segment Source edge containing the interval.
     * @param flipped Whether the axis-aligned segment runs in reverse.
     * @param ordered Whether both control rays enclose the curve.
     * @return True when the overlap was linked to both segments.
     */
    bool InsertCoincidence(const GraphSegment* segment, bool flipped, bool ordered);

    /*
     * Please keep this in sync with debugInsertCoincidence()
     */

    /**
     * @brief Insert the registry of overlapping intervals.
     * @param coin Shared run under examination.
     */
    void InsertCoincidence(GraphSpan* coin) {
        if (ContainsCoincidence(coin)) {
            return;
        }

        GraphSpan* coinNext = coin->coincident_;
        coin->coincident_   = this->coincident_;
        this->coincident_   = coinNext;
    }

    /**
     * @brief Test whether the geometry is canceled.
     * @return True when the geometry is canceled.
     */
    bool IsCanceled() const {
        return wind_value_ == 0 && opp_value_ == 0;
    }

    /**
     * @brief Test whether the geometry is coincident.
     * @return True when the geometry is coincident.
     */
    bool IsCoincident() const {
        return coincident_ != this;
    }

    /**
     * @brief Record that the interval already has an overlap entry.
     */
    void MarkAdded() {
        already_added_ = true;
    }

    /**
     * @brief Read the next link in traversal order.
     * @return Borrowed next link in traversal order within this operation.
     */
    GraphSpanBase* Next() const {
        return next_;
    }

    /**
     * @brief Read the accumulated count of the other operand.
     * @return Accumulated count of the other operand.
     */
    int OppSum() const {
        return opp_sum_;
    }

    /**
     * @brief Read the signed contribution of the other operand.
     * @return Signed contribution of the other operand.
     */
    int OppValue() const {
        return opp_value_;
    }

    /**
     * @brief Detach a no-longer-needed interval from the active chain.
     * @param kept Surviving location after the merge.
     */
    void Release(const GraphPtT* kept);

    /**
     * @brief Record the completion flag for boundary traversal.
     * @param done Indicates that traversal of this branch has completed.
     */
    void SetDone(bool done) {
        done_ = done;
    }

    /**
     * @brief Record the next link in traversal order.
     * @param nextT Next parameter in increasing order.
     */
    void SetNext(GraphSpanBase* nextT) {
        next_ = nextT;
    }

    /**
     * @brief Record the accumulated count of the other operand.
     * @param oppSum Accumulated crossing count for the opposite operand.
     */
    void SetOppSum(int oppSum);

    /**
     * @brief Record the signed contribution of the other operand.
     * @param oppValue Signed contribution of the opposite edge.
     */
    void SetOppValue(int oppValue) {
        opp_value_ = oppValue;
    }

    /**
     * @brief Record the forward incidence at the junction.
     * @param angle Incident direction at the junction.
     */
    void SetToAngle(GraphAngle* angle) {
        to_angle_ = angle;
    }

    /**
     * @brief Record the accumulated signed crossing count.
     * @param windSum Signed count on the classified face.
     */
    void SetWindSum(int windSum);

    /**
     * @brief Record the signed contribution of this edge.
     * @param windValue Signed change across the current edge.
     */
    void SetWindValue(int windValue) {
        wind_value_ = windValue;
    }

    /**
     * @brief Find a start location with a resolvable angular order.
     * @param contourHead First contour in the current arrangement.
     * @return True when a starting winding could be assigned.
     */
    bool SortableTop(GraphContour* contourHead);

    /**
     * @brief Read the forward incidence at the junction.
     * @return Borrowed forward incidence at the junction within this operation.
     */
    GraphAngle* ToAngle() const {
        return to_angle_;
    }

    /**
     * @brief Read the accumulated signed crossing count.
     * @return Accumulated signed crossing count.
     */
    int WindSum() const {
        return wind_sum_;
    }

    /**
     * @brief Read the signed contribution of this edge.
     * @return Signed contribution of this edge.
     */
    int WindValue() const {
        return wind_value_;
    }

    /*
     * no direct access to internals to avoid treating a span base as a span
     */
private:

    /*
     * linked list of spans coincident with this one (may point to itself)
     */

    /**
     * @brief Coincident intervals associated with this fragment.
     */
    GraphSpan* coincident_;

    /*
     * points to next angle from span start to end
     */

    /**
     * @brief Directed incidence leaving toward higher parameter values.
     */
    GraphAngle* to_angle_;

    /*
     * next intersection point
     */

    /**
     * @brief Successor in traversal order.
     */
    GraphSpanBase* next_;

    /*
     * accumulated from contours surrounding this one.
     */

    /**
     * @brief Signed winding count on the classified side of the span.
     */
    int wind_sum_;

    /*
     * for binary operators: the opposite winding sum
     */

    /**
     * @brief Accumulated winding count of the opposite operand.
     */
    int opp_sum_;

    /*
     * 0 == canceled; 1 == normal; >1 == coincident
     */

    /**
     * @brief Signed contribution when crossing this interval.
     */
    int wind_value_;

    /*
     * normally 0 -- when binary coincident edges combine, opp value goes here
     */

    /**
     * @brief Signed contribution from the opposite operand.
     */
    int opp_value_;

    /*
     * specifies direction and t value to try next
     */

    /**
     * @brief Attempt index for finding a sortable initial crossing.
     */
    int top_t_try_;

    /*
     * if set, this span to next higher T has been processed
     */

    /**
     * @brief Whether this portion of the arrangement has been consumed.
     */
    bool done_;

    /**
     * @brief Whether this overlap was previously registered.
     */
    bool already_added_;
};

}

#endif
