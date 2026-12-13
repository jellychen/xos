/**
 * @file intersection-helper.h
 * @brief Dispatch candidate edge pairs by orientation and polynomial degree.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_INTERSECTION_INTERSECTION_HELPER_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_INTERSECTION_INTERSECTION_HELPER_H

#include "../curve/point.h"
#include "../graph/contour.h"
#include "../graph/segment.h"
#include "../storage.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Dispatches edge pairs to solvers chosen by degree and orientation.
 */
class IntersectionHelper {
public:

    /**
     * @brief Distinguishes axis-aligned lines from general lines and curved edges.
     */
    enum SegmentType {
        /**
         * @brief Horizontal line segment for segment type.
         */
        HORIZONTAL_LINE_SEGMENT = -1,

        /**
         * @brief Vertical line segment for segment type.
         */
        VERTICAL_LINE_SEGMENT = 0,

        /**
         * @brief Line segment for segment type.
         */
        LINE_SEGMENT = ContourPath::LINE_VERB,

        /**
         * @brief Quadratic segment for segment type.
         */
        QUAD_SEGMENT = ContourPath::QUAD_VERB,

        /**
         * @brief Conic segment for segment type.
         */
        CONIC_SEGMENT = ContourPath::CONIC_VERB,

        /**
         * @brief Cubic segment for segment type.
         */
        CUBIC_SEGMENT = ContourPath::CUBIC_VERB,
    };

    /**
     * @brief Move the active cursor to the next unprocessed interval.
     * @return True when another interval is available.
     */
    bool Advance() {
        segment_ = segment_->Next();
        return segment_ != nullptr;
    }

    /**
     * @brief Read the maximum vertical coordinate.
     * @return Maximum vertical coordinate.
     */
    Scalar Bottom() const {
        return Bounds().bottom_;
    }

    /**
     * @brief Read the axis-aligned enclosure in path units.
     * @return Borrowed axis-aligned enclosure in path units within this operation.
     */
    const GraphBounds& Bounds() const {
        return segment_->Bounds();
    }

    /**
     * @brief Read the owning contour.
     * @return Borrowed owning contour within this operation.
     */
    GraphContour* Contour() const {
        return segment_->Contour();
    }

    /**
     * @brief Initialize the state required before the first traversal.
     * @param contour Contour owning the source edge.
     */
    void Init(GraphContour* contour) {
        segment_ = contour->First();
    }

    /**
     * @brief Read the minimum horizontal coordinate.
     * @return Minimum horizontal coordinate.
     */
    Scalar Left() const {
        return Bounds().left_;
    }

    /**
     * @brief Read the controls in increasing parameter order.
     * @return Borrowed controls in increasing parameter order within this operation.
     */
    const FloatPoint* Pts() const {
        return segment_->Pts();
    }

    /**
     * @brief Read the maximum horizontal coordinate.
     * @return Maximum horizontal coordinate.
     */
    Scalar Right() const {
        return Bounds().right_;
    }

    /**
     * @brief Read the source edge.
     * @return Borrowed source edge within this operation.
     */
    GraphSegment* Segment() const {
        return segment_;
    }

    /**
     * @brief Read the segment type.
     * @return Curve category used to select the contact solver.
     */
    SegmentType GetSegmentType() const {
        SegmentType type = (SegmentType)segment_->Verb();
        if (type != LINE_SEGMENT) {
            return type;
        }
        if (segment_->IsHorizontal()) {
            return HORIZONTAL_LINE_SEGMENT;
        }
        if (segment_->IsVertical()) {
            return VERTICAL_LINE_SEGMENT;
        }
        return LINE_SEGMENT;
    }

    /**
     * @brief Resume the search beyond the supplied split location.
     * @param after Position after which to link the new node.
     * @return True when another interval remains beyond the starting location.
     */
    bool StartAfter(const IntersectionHelper& after) {
        segment_ = after.segment_->Next();
        return segment_ != nullptr;
    }

    /**
     * @brief Read the minimum vertical coordinate.
     * @return Minimum vertical coordinate.
     */
    Scalar Top() const {
        return Bounds().top_;
    }

    /**
     * @brief Read the middle control weight for a rational quadratic.
     * @return Middle control weight for a rational quadratic.
     */
    Scalar Weight() const {
        return segment_->Weight();
    }

    /**
     * @brief Read the horizontal component in path units.
     * @return Horizontal position in path units.
     */
    Scalar X() const {
        return Bounds().left_;
    }

    /**
     * @brief Test whether the horizontal coordinate runs in reverse.
     * @return True when horizontal traversal runs from right to left.
     */
    bool XFlipped() const {
        return X() != Pts()[0].x_;
    }

    /**
     * @brief Read the vertical component in path units.
     * @return Vertical position in path units.
     */
    Scalar Y() const {
        return Bounds().top_;
    }

    /**
     * @brief Test whether the vertical coordinate runs in reverse.
     * @return True when vertical traversal runs from bottom to top.
     */
    bool YFlipped() const {
        return Y() != Pts()[0].y_;
    }

private:

    /**
     * @brief Source edge containing this split location.
     */
    GraphSegment* segment_;
};

}

#endif
