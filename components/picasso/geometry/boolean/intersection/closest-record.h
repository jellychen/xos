/**
 * @file closest-record.h
 * @brief Closest endpoint pair across two parameter intervals.
 */

/*
 * Copyright 2014 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_INTERSECTION_CLOSEST_RECORD_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_INTERSECTION_CLOSEST_RECORD_H

#include "intersections.h"
#include "subdivision.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Records the endpoint pair with the smallest candidate separation.
 */
struct ClosestRecord {
    /**
     * @brief Compare the keys used to order the sweep.
     * @param rh Other value in this component-wise operation.
     * @return True when this key sorts first.
     */
    bool operator<(const ClosestRecord& rh) const {
        return closest_ < rh.closest_;
    }

    /**
     * @brief Register the intersection.
     * @param intersections Destination for matching parameters and coordinates.
     */
    void AddIntersection(Intersections* intersections) const {
        double r1t = c1_index_ ? c1_span_->EndT() : c1_span_->StartT();
        double r2t = c2_index_ ? c2_span_->EndT() : c2_span_->StartT();
        intersections->Insert(r1t, r2t, c1_span_->Part()[c1_index_]);
    }

    /**
     * @brief Locate the terminal split location.
     * @param span1 First interval of the pair.
     * @param span2 Second interval of the pair.
     * @param c1Index Endpoint index on the first curve.
     * @param c2Index Endpoint index on the second curve.
     */
    void FindEnd(const TSpan* span1, const TSpan* span2, int c1Index, int c2Index) {
        const TCurve& c1 = span1->Part();
        const TCurve& c2 = span2->Part();
        if (!c1[c1Index].ApproximatelyEqual(c2[c2Index])) {
            return;
        }
        double dist = c1[c1Index].DistanceSquared(c2[c2Index]);
        if (closest_ < dist) {
            return;
        }
        c1_span_    = span1;
        c2_span_    = span2;
        c1_start_t_ = span1->StartT();
        c1_end_t_   = span1->EndT();
        c2_start_t_ = span2->StartT();
        c2_end_t_   = span2->EndT();
        c1_index_   = c1Index;
        c2_index_   = c2Index;
        closest_    = dist;
    }

    /**
     * @brief Test whether two fragments can share an endpoint.
     * @param mate Matching interval on the other curve.
     * @return True when the fragment can connect to the candidate.
     */
    bool MatesWith(const ClosestRecord& mate) const {
        return c1_span_ == mate.c1_span_ || c1_span_->EndT() == mate.c1_span_->StartT() ||
               c1_span_->StartT() == mate.c1_span_->EndT() || c2_span_ == mate.c2_span_ ||
               c2_span_->EndT() == mate.c2_span_->StartT() ||
               c2_span_->StartT() == mate.c2_span_->EndT();
    }

    /**
     * @brief Combine compatible entries while preserving their incident links.
     * @param mate Matching interval on the other curve.
     */
    void Merge(const ClosestRecord& mate) {
        c1_span_  = mate.c1_span_;
        c2_span_  = mate.c2_span_;
        closest_  = mate.closest_;
        c1_index_ = mate.c1_index_;
        c2_index_ = mate.c2_index_;
    }

    /**
     * @brief Restore the initial state for another input.
     */
    void Reset() {
        closest_ = FLT_MAX;
    }

    /**
     * @brief Reconcile the current endpoint with the pending contour.
     * @param mate Matching interval on the other curve.
     */
    void Update(const ClosestRecord& mate) {
        c1_start_t_ = std::min(c1_start_t_, mate.c1_start_t_);
        c1_end_t_   = std::max(c1_end_t_, mate.c1_end_t_);
        c2_start_t_ = std::min(c2_start_t_, mate.c2_start_t_);
        c2_end_t_   = std::max(c2_end_t_, mate.c2_end_t_);
    }

    /**
     * @brief Refined interval on curve 1.
     */
    const TSpan* c1_span_;

    /**
     * @brief Refined interval on curve 2.
     */
    const TSpan* c2_span_;

    /**
     * @brief Lower parameter on curve 1.
     */
    double c1_start_t_;

    /**
     * @brief Upper parameter on curve 1.
     */
    double c1_end_t_;

    /**
     * @brief Lower parameter on curve 2.
     */
    double c2_start_t_;

    /**
     * @brief Upper parameter on curve 2.
     */
    double c2_end_t_;

    /**
     * @brief Candidate with the smallest recorded separation.
     */
    double closest_;

    /**
     * @brief Endpoint index on curve 1.
     */
    int c1_index_;

    /**
     * @brief Endpoint index on curve 2.
     */
    int c2_index_;
};

}

#endif
