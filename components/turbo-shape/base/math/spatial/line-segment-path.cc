/**
 * @file line-segment-path.cc
 * @brief Line segment path for geometry primitives.
 */

#include "line-segment-path.h"

namespace XOS::TS::Math3D {

/**
 * @brief Restores the initial state.
 */
void LineSegmentPath::Reset() {
    /*
     * Reset the start state of the path.
     */
    start_ = false;

    /*
     * Reset the number of line segments.
     */
    line_to_segments_count_ = 0;
}

/**
 * @brief Moves the to.
 * @param point Point in model coordinates.
 */
void LineSegmentPath::MoveTo(const glm::vec3& point) {
    start_point_ = point;

    last_ = point;

    start_ = true;

    line_to_segments_count_ = 0;
}

/**
 * @brief Appends a segment from the current endpoint to the new position.
 * @param point Point in model coordinates.
 * @throws std::runtime_error LineSegmentPath not start.
 */
void LineSegmentPath::LineTo(const glm::vec3& point) {
    if (!start_) {
        throw std::runtime_error("LineSegmentPath not start");
    }

    if (XOS::TS::Math::Equals(point, last_)) {
        return;
    }

    /*
     * Increase the line segment count.
     */
    line_to_segments_count_++;

    LineSegment segment(last_, point);

    /*
     * Append the segment to the path.
     */
    Append(segment);

    last_ = point;
}

/**
 * @brief Connects the final endpoint to the start of the path.
 * @throws std::runtime_error LineSegmentPath not start.
 */
void LineSegmentPath::Close() {
    /*
     * Close the path if it is not already closed.
     */
    if (!start_) {
        throw std::runtime_error("LineSegmentPath not start");
    }

    if (line_to_segments_count_ >= 2) {
        if (!XOS::TS::Math::Equals(start_point_, last_)) {
            LineSegment segment(last_, start_point_);
            Append(segment);
        }
    }

    start_ = false;
}

}
