/**
 * @file angle.h
 * @brief Cyclic ordering of outgoing directions at contour junctions.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_ANGLE_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_ANGLE_H

#include "../curve/arithmetic.h"
#include "../curve/curve.h"
#include "../intersection/line-parameters.h"
#include "../storage.h"

namespace XOS::Picasso::Detail::Boolean {

class GraphCoincidence;
class GraphContour;
class GraphPtT;
class GraphSegment;
class GraphSpan;
class GraphSpanBase;
struct DoublePoint;
struct DoubleVector;

/**
 * @brief Orders directed spans in a circular list about a shared vertex.
 */
class GraphAngle {
public:

    /**
     * @brief Selects the winding contributions to propagate around a junction.
     */
    enum IncludeType {
        /**
         * @brief Accumulate the signed count of a single contour set.
         */
        UNARY_WINDING,

        /**
         * @brief Use crossing parity for one contour set.
         */
        UNARY_XOR,

        /**
         * @brief Use contributions from the current operand.
         */
        BINARY_SINGLE,

        /**
         * @brief Use contributions from the opposite operand.
         */
        BINARY_OPP,
    };

    /**
     * @brief Compare the full control extent with the trial separation.
     * @param dist Trial separation in path units.
     * @return Longest distance between controls divided by the supplied separation.
     */
    double DistEndRatio(double dist) const;

    /**
     * @brief Read the terminal split location.
     * @return Borrowed terminal split location within this operation.
     */
    GraphSpanBase* End() const {
        return end_;
    }

    /**
     * @brief Place a candidate in geometric order and reconcile duplicate entries.
     * @param angle Incident direction at the junction.
     * @return True when the candidate could be integrated into the existing order.
     */
    bool Insert(GraphAngle* angle);

    /**
     * @brief Read the last interval assigned a winding count.
     * @return Borrowed last interval assigned a winding count within this operation.
     */
    GraphSpanBase* LastMarked() const;

    /**
     * @brief Search the circular incidence list for the requested entry.
     * @param angle Incident direction at the junction.
     * @return True when the incidence belongs to this circular chain.
     */
    bool LoopContains(const GraphAngle* angle) const;

    /**
     * @brief Count all incidences encountered before returning to the starting edge.
     * @return Number of directed incidences in the circular list.
     */
    int LoopCount() const;

    /**
     * @brief Read the next link in traversal order.
     * @return Borrowed next link in traversal order within this operation.
     */
    GraphAngle* Next() const {
        return next_;
    }

    /**
     * @brief Read the previous link in traversal order.
     * @return Borrowed previous link in traversal order within this operation.
     */
    GraphAngle* Previous() const;

    /**
     * @brief Read the source edge.
     * @return Borrowed source edge within this operation.
     */
    GraphSegment* Segment() const;

    /**
     * @brief Replace the stored geometry with the supplied components.
     * @param start Incident vertex at the common origin.
     * @param end Endpoint determining the direction.
     */
    void Set(GraphSpanBase* start, GraphSpanBase* end);

    /**
     * @brief Record the last interval assigned a winding count.
     * @param marked Last interval assigned a winding count.
     */
    void SetLastMarked(GraphSpanBase* marked) {
        last_marked_ = marked;
    }

    /**
     * @brief Read the initial split location.
     * @return Borrowed initial split location within this operation.
     */
    GraphSpanBase* Start() const {
        return start_;
    }

    /**
     * @brief Select the lower-parameter span for a directed edge.
     * @return Borrowed graph span within the current operation.
     */
    GraphSpan* Starter();

    /**
     * @brief Check whether tangent comparison requires a second geometric test.
     * @return True when tangent order needs a secondary test.
     */
    bool TangentsAmbiguous() const {
        return tangents_ambiguous_;
    }

    /**
     * @brief Check whether direction ordering failed at the current junction.
     * @return True when no consistent direction order was found.
     */
    bool Unorderable() const {
        return unorderable_;
    }

private:

    /**
     * @brief Determine whether this direction belongs between the candidate and its
     *     successor.
     * @param test Candidate to compare with the current geometry.
     * @return True when the candidate can precede this direction in cyclic order.
     */
    bool After(GraphAngle* test);

    /**
     * @brief Correct the angular comparison after translating both origins.
     * @param test Candidate to compare with the current geometry.
     * @param order Relative angular order of the two candidates.
     */
    void AlignmentSameSide(const GraphAngle* test, int* order) const;

    /**
     * @brief Test whether the angular sweep crosses the positive horizontal ray.
     * @return True when the sector range wraps past the positive horizontal axis.
     */
    bool CheckCrossesZero() const;

    /**
     * @brief Distinguish nearly parallel directions at the junction.
     * @param rh Right operand of the comparison.
     * @return True when the directions are effectively parallel.
     */
    bool CheckParallel(GraphAngle* rh);

    /**
     * @brief Classify the direction by the angular extent of its control hull.
     * @return True when the angle could be placed in the cyclic order.
     */
    bool ComputeSector();

    /**
     * @brief Compare the angular ranges of the two control polygons.
     * @param rh Right operand of the comparison.
     * @return Relative orientation or an ambiguous ordering.
     */
    int ConvexHullOverlaps(const GraphAngle* rh);

    /**
     * @brief Use endpoint orientation to break a tangent tie.
     * @param rh Right operand of the comparison.
     * @param inside Receives the side classification when the comparison is conclusive.
     * @return True when the endpoint comparison resolves the order.
     */
    bool EndToSide(const GraphAngle* rh, bool* inside) const;

    /**
     * @brief Check whether the terminal portions meet before their endpoints.
     * @param rh Right operand of the comparison.
     * @return True when the two terminal sections meet.
     */
    bool EndsIntersect(GraphAngle* rh);

    /**
     * @brief Locate the sector.
     * @param verb Command selecting the curve degree and storage layout.
     * @param x Horizontal coordinate or scalar component.
     * @param y Vertical coordinate or scalar component.
     * @return Angular sector in thirty-seconds of a turn.
     */
    int FindSector(ContourPath::Verb verb, double x, double y) const;

    /**
     * @brief Read the shared state of this operation.
     * @return Borrowed shared state of this operation within this operation.
     */
    GraphGlobalState* GlobalState() const;

    /**
     * @brief Determine which side of the directed line contains the controls.
     * @param origin Reference point for the orientation calculation.
     * @param line Directed line used for projection or intersection.
     * @param test Candidate to compare with the current geometry.
     * @param useOriginal Whether to compare the controls before endpoint alignment.
     * @return Sign of the common side, or zero for an inconclusive test.
     */
    int LineOnOneSide(
        const DoublePoint&  origin,
        const DoubleVector& line,
        const GraphAngle*   test,
        bool                useOriginal) const;

    /**
     * @brief Determine which side of the directed line contains the controls.
     * @param test Candidate to compare with the current geometry.
     * @param useOriginal Whether to compare the controls before endpoint alignment.
     * @return Sign of the common side, or zero for an inconclusive test.
     */
    int LineOnOneSide(const GraphAngle* test, bool useOriginal);

    /**
     * @brief Verify the relative side before translating the origins.
     * @param test Candidate to compare with the current geometry.
     * @return Relative side before endpoint alignment.
     */
    int LinesOnOriginalSide(const GraphAngle* test);

    /**
     * @brief Combine compatible entries while preserving their incident links.
     * @param angle Incident direction at the junction.
     * @return True when the entries can share a single chain.
     */
    bool Merge(GraphAngle* angle);

    /**
     * @brief Read the midpoint of the parameter interval.
     * @return Midpoint of the parameter interval.
     */
    double MidT() const;

    /**
     * @brief Probe the middle of the curve to distinguish nearly equal tangents.
     * @param rh Right operand of the comparison.
     * @param inside Receives the side classification when the comparison is conclusive.
     * @return True when the interior probe resolves the angular order.
     */
    bool MidToSide(const GraphAngle* rh, bool* inside) const;

    /**
     * @brief Test whether the directions lie on opposite sides of the reference line.
     * @param rh Right operand of the comparison.
     * @return True when the directions occupy different half-planes.
     */
    bool OppositePlanes(const GraphAngle* rh) const;

    /*
     * false == this < rh ; true == this > rh; -1 == unorderable
     */

    /**
     * @brief Read the angular order of the two directed edges.
     * @param rh Right operand of the comparison.
     * @return Zero for an earlier angle, one for a later angle, or minus one if ambiguous.
     */
    int Orderable(GraphAngle* rh);

    /**
     * @brief Record the sector.
     */
    void SetSector();

    /**
     * @brief Record the spans.
     */
    void SetSpans();

    /**
     * @brief Test whether the two tangent rays separate at the current scale.
     * @param rh Right operand of the comparison.
     * @param s0xt0 Signed cross product of the two starting directions.
     * @return True when the directions separate at the scale of the control hull.
     */
    bool TangentsDiverge(const GraphAngle* rh, double s0xt0);

    /*
     * the curve from start to end
     */

    /**
     * @brief Unadjusted controls retained across comparisons at the same junction.
     */
    DCurve original_curve_part_;

    /*
     * the curve from start to end offset as needed
     */

    /**
     * @brief Geometry translated to the shared origin for angular comparisons.
     */
    DCurveSweep part_;

    /**
     * @brief Signed offset relative to the reference direction.
     */
    double side_;

    /*
     * used only to sort a pair of lines or line-like sections
     */

    /**
     * @brief Implicit line used to order nearly straight fragments.
     */
    LineParameters tangent_half_;

    /**
     * @brief Successor in traversal order.
     */
    GraphAngle* next_;

    /**
     * @brief Most recent interval assigned a winding count.
     */
    GraphSpanBase* last_marked_;

    /**
     * @brief Initial split location in the direction of travel.
     */
    GraphSpanBase* start_;

    /**
     * @brief Terminal split location in the direction of travel.
     */
    GraphSpanBase* end_;

    /**
     * @brief Endpoint used for the last angular range calculation.
     */
    GraphSpanBase* computed_end_;

    /**
     * @brief Bit set of angular sectors covered by the control hull.
     */
    int sector_mask_;

    /*
     * in 32nds of a circle
     */

    /**
     * @brief First occupied angular sector in thirty-seconds of a turn.
     */
    int8_t sector_start_;

    /**
     * @brief Last occupied angular sector in thirty-seconds of a turn.
     */
    int8_t sector_end_;

    /**
     * @brief Whether angular comparisons failed to establish a consistent order.
     */
    bool unorderable_;

    /**
     * @brief Whether the angular range still needs refinement.
     */
    bool compute_sector_;

    /**
     * @brief Whether the stored angular range is available for ordering.
     */
    bool computed_sector_;

    /**
     * @brief Whether the adjacent edges need a shared-interval check.
     */
    bool check_coincidence_;

    /**
     * @brief Whether tangent directions alone fail to determine cyclic order.
     */
    bool tangents_ambiguous_;
};

}

#endif
