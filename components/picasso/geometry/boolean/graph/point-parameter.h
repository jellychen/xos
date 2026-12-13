/**
 * @file point-parameter.h
 * @brief Circular list linking equivalent segment parameters at a vertex.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_POINT_PARAMETER_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_POINT_PARAMETER_H

#include "../curve/arithmetic.h"

namespace XOS::Picasso::Detail::Boolean {

class GraphAngle;
class GraphCoincidence;
class GraphContour;
class GraphSegment;
class GraphSpan;
class GraphSpanBase;

/**
 * @brief Associates a geometric vertex with one parameter on an incident segment.
 */
class GraphPtT {
public:

    /**
     * @brief Flags used to classify graph point parameter state.
     */
    enum {
        /**
         * @brief Is alias for endpoint classification.
         */
        IS_ALIAS = 1,

        /**
         * @brief Is duplicate for endpoint classification.
         */
        IS_DUPLICATE = 1
    };

    /**
     * @brief Check whether the current interval contributes to the selected boundary.
     * @return Borrowed graph point parameter within the current operation.
     */
    const GraphPtT* Active() const;

    /**
     * @brief Link the corresponding split location on the opposite segment.
     * @param opp Corresponding geometry on the other side of the contact.
     * @param oppPrev Previous vertex on the opposite segment.
     */
    void AddOpp(GraphPtT* opp, GraphPtT* oppPrev) {
        GraphPtT* oldNext = this->next_;

        this->next_ = opp;

        oppPrev->next_ = oldNext;
    }

    /**
     * @brief Identify a second representation of the same split parameter.
     * @return True when two distinct links refer to the same parameter.
     */
    bool Alias() const;

    /**
     * @brief Determine whether the selected interval is part of a shared run.
     * @return True when the contact belongs to a shared interval.
     */
    bool Coincident() const {
        return coincident_;
    }

    /**
     * @brief Check whether the candidate is inside the represented range.
     * @param check Candidate vertex to locate in the incidence ring.
     * @return True when the supplied value lies in the represented range.
     */
    bool Contains(const GraphPtT* check) const;

    /**
     * @brief Check whether the candidate is inside the represented range.
     * @param segment Source edge containing the interval.
     * @param pt Candidate position in path coordinates.
     * @return True when the supplied value lies in the represented range.
     */
    bool Contains(const GraphSegment* segment, const FloatPoint& pt) const;

    /**
     * @brief Check whether the candidate is inside the represented range.
     * @param segment Source edge containing the interval.
     * @param t Normalized curve parameter.
     * @return True when the supplied value lies in the represented range.
     */
    bool Contains(const GraphSegment* segment, double t) const;

    /**
     * @brief Check whether the candidate is inside the represented range.
     * @param check Candidate vertex to locate in the incidence ring.
     * @return Borrowed graph point parameter within the current operation.
     */
    const GraphPtT* Contains(const GraphSegment* check) const;

    /**
     * @brief Read the owning contour.
     * @return Borrowed owning contour within this operation.
     */
    GraphContour* Contour() const;

    /**
     * @brief Check whether the vertex has been detached from the live ring.
     * @return True when the vertex was detached.
     */
    bool Deleted() const {
        return deleted_;
    }

    /**
     * @brief Detect a contact already represented by the current vertex.
     * @return True when the current coordinate is already represented.
     */
    bool Duplicate() const {
        return duplicate_pt_;
    }

    /**
     * @brief Search for a matching entry among live candidates.
     * @param segment Source edge containing the interval.
     * @return Borrowed graph point parameter within the current operation.
     */
    const GraphPtT* Find(const GraphSegment* segment) const;

    /**
     * @brief Read the shared state of this operation.
     * @return Borrowed shared state of this operation within this operation.
     */
    GraphGlobalState* GlobalState() const;

    /**
     * @brief Initialize the state required before the first traversal.
     * @param span Split interval under consideration.
     * @param t Normalized curve parameter.
     * @param pt Candidate position in path coordinates.
     * @param duplicate Whether this position already occurs in the vertex ring.
     */
    void Init(GraphSpanBase* span, double t, const FloatPoint& pt, bool duplicate);

    /**
     * @brief Place a candidate in geometric order and reconcile duplicate entries.
     * @param span Split interval under consideration.
     */
    void Insert(GraphPtT* span) {
        span->next_ = next_;
        next_       = span;
    }

    /**
     * @brief Read the next link in traversal order.
     * @return Borrowed next link in traversal order within this operation.
     */
    const GraphPtT* Next() const {
        return next_;
    }

    /**
     * @brief Read the next link in traversal order.
     * @return Borrowed next link in traversal order within this operation.
     */
    GraphPtT* Next() {
        return next_;
    }

    /**
     * @brief Test whether the parameter identifies an endpoint.
     * @return True when the parameter corresponds to an endpoint.
     */
    bool OnEnd() const;

    /*
     * returns nullptr if this is already in the opp ptT loop
     */

    /**
     * @brief Read the previous vertex on the opposite segment.
     * @param opp Corresponding geometry on the other side of the contact.
     * @return Borrowed previous vertex on the opposite segment within this operation.
     */
    GraphPtT* OppPrev(const GraphPtT* opp) const {
        /*
         * find the fOpp ptr to opp
         */
        GraphPtT* oppPrev = opp->next_;
        if (oppPrev == this) {
            return nullptr;
        }
        while (oppPrev->next_ != opp) {
            oppPrev = oppPrev->next_;
            if (oppPrev == this) {
                return nullptr;
            }
        }
        return oppPrev;
    }

    /**
     * @brief Check whether the two parameter ranges share any portion.
     * @param s1 Initial location of the first range.
     * @param e1 Terminal location on the first interval.
     * @param s2 Initial location of the second range.
     * @param e2 Terminal location on the second interval.
     * @param sOut Receives the start of the overlap.
     * @param eOut Receives the end of the shared interval.
     * @return True when the ranges have a common portion.
     */
    static bool Overlaps(
        const GraphPtT*  s1,
        const GraphPtT*  e1,
        const GraphPtT*  s2,
        const GraphPtT*  e2,
        const GraphPtT** sOut,
        const GraphPtT** eOut) {
        const GraphPtT* start1 = s1->t_ < e1->t_ ? s1 : e1;
        const GraphPtT* start2 = s2->t_ < e2->t_ ? s2 : e2;
        *sOut                  = Between(s1->t_, start2->t_, e1->t_)   ? start2
                                 : Between(s2->t_, start1->t_, e2->t_) ? start1
                                                                       : nullptr;
        const GraphPtT* end1   = s1->t_ < e1->t_ ? e1 : s1;
        const GraphPtT* end2   = s2->t_ < e2->t_ ? e2 : s2;
        *eOut                  = Between(s1->t_, end2->t_, e1->t_)   ? end2
                                 : Between(s2->t_, end1->t_, e2->t_) ? end1
                                                                     : nullptr;
        if (*sOut == *eOut) {
            return false;
        }

        return *sOut && *eOut;
    }

    /**
     * @brief Check whether another incidence represents the same coordinate.
     * @param check Candidate vertex to locate in the incidence ring.
     * @return True when a matching position occurs earlier in the ring.
     */
    bool PtAlreadySeen(const GraphPtT* check) const;

    /**
     * @brief Read the previous link in traversal order.
     * @return Borrowed previous link in traversal order within this operation.
     */
    GraphPtT* Prev();

    /**
     * @brief Read the source edge.
     * @return Borrowed source edge within this operation.
     */
    const GraphSegment* Segment() const;

    /**
     * @brief Read the source edge.
     * @return Borrowed source edge within this operation.
     */
    GraphSegment* Segment();

    /**
     * @brief Mark the interval as part of a shared boundary.
     */
    void SetCoincident() const {
        coincident_ = true;
    }

    /**
     * @brief Mark the vertex as detached from the live ring.
     */
    void SetDeleted();

    /**
     * @brief Record the incident interval.
     * @param span Split interval under consideration.
     */
    void SetSpan(const GraphSpanBase* span) {
        span_ = const_cast<GraphSpanBase*>(span);
    }

    /**
     * @brief Read the incident interval.
     * @return Borrowed incident interval within this operation.
     */
    const GraphSpanBase* Span() const {
        return span_;
    }

    /**
     * @brief Read the incident interval.
     * @return Borrowed incident interval within this operation.
     */
    GraphSpanBase* Span() {
        return span_;
    }

    /**
     * @brief Select the lower-parameter span for a directed edge.
     * @param end End of the directed interval.
     * @return Borrowed graph point parameter within the current operation.
     */
    const GraphPtT* Starter(const GraphPtT* end) const {
        return t_ < end->t_ ? this : end;
    }

    /**
     * @brief Normalized location along the source curve.
     */
    double t_;

    /*
     * cache of point value at this t
     */

    /**
     * @brief Contact position in path coordinates.
     */
    FloatPoint pt_;

protected:

    /*
     * contains winding data
     */

    /**
     * @brief Current parameter interval on the source segment.
     */
    GraphSpanBase* span_;

    /*
     * intersection on opposite curve or alias on this curve
     */

    /**
     * @brief Next incident parameter in the circular vertex list.
     */
    GraphPtT* next_;

    /*
     * set if removed from span list
     */

    /**
     * @brief Whether this vertex has been unlinked from its span.
     */
    bool deleted_;

    /*
     * set if identical pt is somewhere in the next loop
     */

    /**
     * @brief Whether a matching coordinate already occurs in the vertex ring.
     */
    bool duplicate_pt_;

    /*
     * below mutable since referrer is otherwise always const
     */

    /*
     * set if at some point a coincident span pointed here
     */

    /**
     * @brief Coincident intervals associated with this fragment.
     */
    mutable bool coincident_;
};

}

#endif
