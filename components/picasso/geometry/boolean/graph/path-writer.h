/**
 * @file path-writer.h
 * @brief Emit closed curved contours and reconnect ambiguous endpoints.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_PATH_WRITER_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_PATH_WRITER_H

#include "../storage.h"

namespace XOS::Picasso::Detail::Boolean {

class GraphPtT;

/*
 * Construct the path one contour at a time.
 * If the contour is closed, copy it to the final output.
 * Otherwise, keep the partial contour for later assembly.
 */

/**
 * @brief Collects closed output contours and joins fragments left by ambiguous junctions.
 */
class ContourPathWriter {
public:

    /**
     * @brief Begin collecting contours under the requested fill convention.
     * @param ft Interior convention for the completed contour stream.
     */
    ContourPathWriter(ContourPathFillType ft);

    /**
     * @brief Pair open fragment endpoints and append the resulting closed contours.
     * @throws std::bad_alloc If scratch or command storage cannot grow.
     */
    void Assemble();

    /**
     * @brief Process a rational quadratic in the output stream.
     * @param pt1 First control of the candidate edge.
     * @param pt2 Second control of the candidate edge.
     * @param weight Middle control weight, ignored for polynomial segments.
     */
    void ConicTo(const FloatPoint& pt1, const GraphPtT* pt2, Scalar weight);

    /**
     * @brief Append a cubic retaining both interior controls.
     * @param pt1 First interior control.
     * @param pt2 Second interior control.
     * @param pt3 Final endpoint.
     */
    void CubicTo(const FloatPoint& pt1, const FloatPoint& pt2, const GraphPtT* pt3);

    /**
     * @brief Coalesce consecutive collinear output edges before emission.
     * @param pt Candidate position in path coordinates.
     * @return True when the new endpoint could be retained.
     */
    bool DeferredLine(const GraphPtT* pt);

    /**
     * @brief Delay starting a contour until it contains a drawable edge.
     * @param pt Candidate position in path coordinates.
     */
    void DeferredMove(const GraphPtT* pt);

    /**
     * @brief Commit a closed contour or retain the fragment for later assembly.
     */
    void FinishContour();

    /**
     * @brief Determine whether the writer needs an initial move.
     * @return True when a move is required before emitting the next edge.
     */
    bool HasMove() const {
        return !first_pt_t_;
    }

    /**
     * @brief Initialize the state required before the first traversal.
     */
    void Init();

    /**
     * @brief Test whether the geometry is closed.
     * @return True when the geometry is closed.
     */
    bool IsClosed() const;

    /**
     * @brief Transfer the completed command stream if all verbs were representable.
     * @return Owned path, or no value for an unsupported command.
     */
    std::optional<ContourPath> NativePath() {
        if (unsupported_) {
            return {};
        }
        return builder_.Detach();
    }

    /**
     * @brief Append a quadratic retaining its interior control.
     * @param pt1 First interior control.
     * @param pt2 Final endpoint.
     */
    void QuadTo(const FloatPoint& pt1, const GraphPtT* pt2);

private:

    /**
     * @brief Test whether the deferred line must end at the previous vertex.
     * @param ptT Position paired with its source parameter.
     * @return True when the new direction requires emitting a corner.
     */
    bool ChangedSlopes(const GraphPtT* ptT) const;

    /**
     * @brief Close the current contour at its starting point.
     */
    void Close();

    /**
     * @brief Read the endpoints of incomplete contours.
     * @return Borrowed endpoints of incomplete contours within this operation.
     */
    const Buffer<const GraphPtT*>& EndPtTs() const {
        return end_pt_ts_;
    }

    /**
     * @brief Extend the current contour with a straight edge.
     */
    void LineTo();

    /**
     * @brief Check whether a new point repeats the last emitted endpoint.
     * @param test Candidate to compare with the current geometry.
     * @return True when the point duplicates the last endpoint.
     */
    bool MatchedLast(const GraphPtT* test) const;

    /**
     * @brief Establish the starting point of the next contour.
     */
    void MoveTo();

    /**
     * @brief Read the open fragments awaiting assembly.
     * @return Borrowed open fragments awaiting assembly within this operation.
     */
    const Storage::TArray<ContourPathBuilder>& Partials() const {
        return partials_;
    }

    /**
     * @brief Determine whether open output fragments remain.
     * @return True when the writer still holds open fragments.
     */
    bool SomeAssemblyRequired();

    /**
     * @brief Reconcile the current endpoint with the pending contour.
     * @param pt Candidate position in path coordinates.
     * @return Position in path coordinates.
     */
    FloatPoint Update(const GraphPtT* pt);

    /**
     * @brief Whether an emitted command lacks a shared path representation.
     */
    bool unsupported_ = false;

    /**
     * @brief Accumulator for completed output contours.
     */
    ContourPathBuilder builder_;

    /*
     * contour under construction
     */

    /**
     * @brief Contour currently being assembled.
     */
    ContourPathBuilder current_;

    /*
     * contours with mismatched starts and ends
     */

    /**
     * @brief Open contour fragments awaiting endpoint pairing.
     */
    Storage::TArray<ContourPathBuilder> partials_;

    /*
     * possible pt values for partial starts and ends
     */

    /**
     * @brief Endpoint candidates for the open output fragments.
     */
    Buffer<const GraphPtT*> end_pt_ts_;

    /*
     * [0] deferred move, [1] deferred line
     */

    /**
     * @brief Pending move and line endpoints in emission order.
     */
    const GraphPtT* defer_[2];

    /*
     * first in current contour
     */

    /**
     * @brief First vertex of the current output contour.
     */
    const GraphPtT* first_pt_t_;
};

}

#endif
