/**
 * @file parameter-span.h
 * @brief Parameter interval and its bounded opposite spans.
 */

/*
 * Copyright 2014 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_INTERSECTION_PARAMETER_SPAN_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_INTERSECTION_PARAMETER_SPAN_H

#include "../curve/rect.h"
#include "contact.h"
#include "parameter-curve.h"

namespace XOS::Picasso::Detail::Boolean {

class Intersections;
class TSect;
class TSpan;
struct DLine;

/**
 * @brief Links fragments on opposing curves that still have overlapping bounds.
 */
struct TSpanBounded {
    /**
     * @brief Opposite intervals whose bounds still overlap this fragment.
     */
    TSpan* bounded_;

    /**
     * @brief Successor in traversal order.
     */
    TSpanBounded* next_;
};

/**
 * @brief Restricts one curve to a live parameter interval during contact refinement.
 */
class TSpan {
public:

    /**
     * @brief Create an interval with no opposing candidates.
     * @param curve Curve participating in the current calculation.
     * @param heap Arena for interval and contact records.
     */
    TSpan(const TCurve& curve, Arena& heap) {
        part_ = curve.Make(heap);
    }

    /**
     * @brief Link a surviving fragment with an overlapping interval on the other curve.
     * @param span Split interval under consideration.
     * @param heap Arena for interval and contact records.
     */
    void AddBounded(TSpan* span, Arena* heap);

    /**
     * @brief Locate the nearest parameter on a restricted interval.
     * @param pt Candidate position in path coordinates.
     * @return Parameter of the closest bounded candidate.
     */
    double ClosestBoundedT(const DoublePoint& pt) const;

    /**
     * @brief Check whether the candidate is inside the represented range.
     * @param t Normalized curve parameter.
     * @return True when the supplied value lies in the represented range.
     */
    bool Contains(double t) const;

    /**
     * @brief Read the upper bound of the parameter interval.
     * @return Upper bound of the parameter interval.
     */
    double EndT() const {
        return end_t_;
    }

    /**
     * @brief Locate the opposite span.
     * @param opp Corresponding geometry on the other side of the contact.
     * @return Borrowed tspan within the current operation.
     */
    TSpan* FindOppSpan(const TSpan* opp) const;

    /**
     * @brief Locate the matching parameter on the opposite curve.
     * @param t Normalized curve parameter.
     * @return Borrowed tspan within the current operation.
     */
    TSpan* FindOppT(double t) const {
        TSpan* result = OppT(t);

        return result;
    }

    /**
     * @brief Look for the matching parameter on the opposite fragment.
     * @param t Normalized curve parameter.
     * @return True when the opposite curve has a corresponding split.
     */
    bool HasOppT(double t) const {
        return ToBool(OppT(t));
    }

    /**
     * @brief Test the control polygons for a possible common point.
     * @param opp Corresponding geometry on the other side of the contact.
     * @param start Start of the directed interval.
     * @param oppStart Initial split on the opposite segment.
     * @return Number of accepted contacts.
     */
    int HullsIntersect(TSpan* opp, bool* start, bool* oppStart);

    /**
     * @brief Initialize the state required before the first traversal.
     * @param c Control geometry in path coordinates.
     */
    void Init(const TCurve& c);

    /**
     * @brief Initialize the axis-aligned enclosure in path units.
     * @param c Control geometry in path coordinates.
     * @return True when the fragment has usable spatial bounds.
     */
    bool InitBounds(const TCurve& c);

    /**
     * @brief Test whether the geometry is bounded.
     * @return True when the geometry is bounded.
     */
    bool IsBounded() const {
        return bounded_ != nullptr;
    }

    /**
     * @brief Solve for contacts between locally linear fragments.
     * @param span Split interval under consideration.
     * @return True when the linearized intervals have a candidate intersection.
     */
    bool LinearsIntersect(TSpan* span);

    /**
     * @brief Project the candidate position onto the chord parameter.
     * @param pt Candidate position in path coordinates.
     * @return Fractional distance along the chord.
     */
    double LinearT(const DoublePoint& pt) const;

    /**
     * @brief Tag the paired intervals as overlapping.
     */
    void MarkCoincident() {
        coin_start_.MarkCoincident();
        coin_end_.MarkCoincident();
    }

    /**
     * @brief Read the next link in traversal order.
     * @return Borrowed next link in traversal order within this operation.
     */
    const TSpan* Next() const {
        return next_;
    }

    /**
     * @brief Reject interior crossings when the hulls touch only at their ends.
     * @param opp Corresponding geometry on the other side of the contact.
     * @param start Start of the directed interval.
     * @param oppStart Initial split on the opposite segment.
     * @param ptsInCommon Number of matching controls.
     * @return True when no interior contact is possible.
     */
    bool OnlyEndPointsInCommon(const TSpan* opp, bool* start, bool* oppStart, bool* ptsInCommon);

    /**
     * @brief Extract the directed fragment between the selected split points.
     * @return Borrowed tcurve within the current operation.
     */
    const TCurve& Part() const {
        return *part_;
    }

    /**
     * @brief Count the controls including both endpoints.
     * @return Number of controls including both endpoints.
     */
    int PointCount() const {
        return part_->PointCount();
    }

    /**
     * @brief Read the first control index.
     * @return Borrowed first control index within this operation.
     */
    const DoublePoint& PointFirst() const {
        return (*part_)[0];
    }

    /**
     * @brief Locate the final control in the current curve representation.
     * @return Borrowed last control index within this operation.
     */
    const DoublePoint& PointLast() const {
        return (*part_)[part_->PointLast()];
    }

    /**
     * @brief Release every link to potentially intersecting intervals.
     * @return True when all opposite links were removed.
     */
    bool RemoveAllBounded();

    /**
     * @brief Unlink a rejected interval pair from both curves.
     * @param opp Corresponding geometry on the other side of the contact.
     * @return True when the opposite link was detached.
     */
    bool RemoveBounded(const TSpan* opp);

    /**
     * @brief Restore the initial state for another input.
     */
    void Reset() {
        bounded_ = nullptr;
    }

    /**
     * @brief Reset the axis-aligned enclosure in path units.
     * @param curve Curve participating in the current calculation.
     */
    void ResetBounds(const TCurve& curve) {
        is_linear_ = is_line_ = false;
        InitBounds(curve);
    }

    /**
     * @brief Divide the working interval into smaller parameter ranges.
     * @param work Scratch storage for intermediate values.
     * @param heap Arena for interval and contact records.
     * @return True when the subdivision produced usable fragments.
     */
    bool Split(TSpan* work, Arena* heap) {
        return SplitAt(work, (work->start_t_ + work->end_t_) * 0.5, heap);
    }

    /**
     * @brief Insert an interval boundary at the specified parameter.
     * @param work Scratch storage for intermediate values.
     * @param t Normalized curve parameter.
     * @param heap Arena for interval and contact records.
     * @return True when the new interval boundary could be inserted.
     */
    bool SplitAt(TSpan* work, double t, Arena* heap);

    /**
     * @brief Read the lower bound of the parameter interval.
     * @return Lower bound of the parameter interval.
     */
    double StartT() const {
        return start_t_;
    }

private:

    /*
     * implementation is for testing only
     */

    /**
     * @brief Reject separated control polygons before recursive refinement.
     * @param opp Corresponding geometry on the other side of the contact.
     * @param start Start of the directed interval.
     * @param oppStart Initial split on the opposite segment.
     * @return Classification of the hull overlap.
     */
    int HullCheck(const TSpan* opp, bool* start, bool* oppStart);

    /**
     * @brief Test the chord approximation against the opposite fragment.
     * @param q2 Second quadratic in the pair.
     * @return Number of accepted contacts.
     */
    int LinearIntersects(const TCurve& q2) const;

    /**
     * @brief Read the corresponding parameter on the other segment.
     * @param t Normalized curve parameter.
     * @return Borrowed corresponding parameter on the other segment within this operation.
     */
    TSpan* OppT(double t) const;

    /**
     * @brief Geometry translated to the shared origin for angular comparisons.
     */
    TCurve* part_;

    /**
     * @brief Next interval sharing this coincident start.
     */
    TCoincident coin_start_;

    /**
     * @brief Next endpoint in the ring of overlapping intervals.
     */
    TCoincident coin_end_;

    /**
     * @brief Opposite intervals whose bounds still overlap this fragment.
     */
    TSpanBounded* bounded_;

    /**
     * @brief Predecessor in traversal order.
     */
    TSpan* prev_;

    /**
     * @brief Successor in traversal order.
     */
    TSpan* next_;

    /**
     * @brief Conservative spatial extent in path coordinates.
     */
    DoubleRect bounds_;

    /**
     * @brief Lower parameter of the current interval.
     */
    double start_t_;

    /**
     * @brief Upper parameter of the current interval.
     */
    double end_t_;

    /**
     * @brief Longer side of the interval enclosure in path units.
     */
    double bounds_max_;

    /**
     * @brief Whether both ends occupy the same geometric location.
     */
    bool collapsed_;

    /**
     * @brief Whether a perpendicular projection has been located.
     */
    bool has_perp_;

    /**
     * @brief Whether the control hull has collapsed onto its chord.
     */
    bool is_linear_;

    /**
     * @brief Whether the fragment can use the straight-edge solver.
     */
    bool is_line_;

    /**
     * @brief Detached nodes available for reuse.
     */
    bool deleted_;
    friend class TSect;
};

}

#endif
