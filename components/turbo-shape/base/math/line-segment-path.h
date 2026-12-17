/**
 * @file line-segment-path.h
 * @brief Line segment path for geometry primitives.
 */

#ifndef TS_BASE_MATH_LINE_SEGMENT_PATH_H
#define TS_BASE_MATH_LINE_SEGMENT_PATH_H

#include "base/require.h"
#include "vector.h"
#include "line-segment-sequence.h"

namespace XOS::TS::Math {

/**
 * @brief Line segment path for geometry.
 */
class LineSegmentPath : public LineSegmentSequence {
public:

    /**
     * @brief Initializes the line segment path with its default state.
     */
    LineSegmentPath() = default;

    /**
     * @brief Restores the initial state.
     */
    void Reset();

    /**
     * @brief Moves the to.
     * @param point Point in model coordinates.
     */
    void MoveTo(const glm::vec2& point);

    /**
     * @brief Appends a segment from the current endpoint to the new position.
     * @param point Point in model coordinates.
     */
    void LineTo(const glm::vec2& point);

    /**
     * @brief Connects the final endpoint to the start of the path.
     */
    void Close();

private:

    /**
     * @brief Start point.
     */
    glm::vec2 start_point_ = {0, 0};

    /**
     * @brief Last.
     */
    glm::vec2 last_ = {0, 0};

    /**
     * @brief Initial position or range boundary.
     */
    bool start_ = false;

    /**
     * @brief Number of line to segments entries.
     */
    size_t line_to_segments_count_ = 0;
};

}

#endif
