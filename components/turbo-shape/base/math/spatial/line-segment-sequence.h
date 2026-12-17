/**
 * @file line-segment-sequence.h
 * @brief Line segment sequence for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_LINE_SEGMENT_SEQUENCE_H
#define TS_BASE_MATH_SPATIAL_LINE_SEGMENT_SEQUENCE_H

#include "base/require.h"
#include "line-segment.h"

namespace XOS::TS::Math3D {

/**
 * @brief Line segment sequence for geometry.
 */
class LineSegmentSequence {
public:

    /**
     * @brief Initializes the line segment sequence with its default state.
     */
    LineSegmentSequence() = default;

    /**
     * @brief Retrieves the segments of the line segment sequence.
     * @return Borrowed segments reference, valid while the underlying storage is unchanged.
     */
    const std::vector<LineSegment>& Segments() const;

    /**
     * @brief Checks whether the line segment sequence contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

    /**
     * @brief Discards the current contents.
     */
    void Clear();

    /**
     * @brief Reports the number of stored elements.
     * @return Number of stored elements.
     */
    std::size_t Count() const;

    /**
     * @brief Adds the supplied elements after the existing data.
     * @param segment Segment.
     * @return True if the requested operation succeeds.
     */
    bool Append(const LineSegment& segment);

protected:

    /**
     * @brief Segments in storage order.
     */
    std::vector<LineSegment> segments_;
};

}

#endif
