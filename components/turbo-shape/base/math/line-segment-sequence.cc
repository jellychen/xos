/**
 * @file line-segment-sequence.cc
 * @brief Line segment sequence for geometry primitives.
 */

#include "line-segment-sequence.h"

namespace XOS::TS::Math {

/**
 * @brief Retrieves the segments of the line segment sequence.
 * @return Borrowed segments reference, valid while the underlying storage is unchanged.
 */
const std::vector<LineSegment>& LineSegmentSequence::Segments() const {
    return segments_;
}

/**
 * @brief Checks whether the line segment sequence contains no elements.
 * @return True when the active range is empty.
 */
bool LineSegmentSequence::Empty() const {
    return segments_.empty();
}

/**
 * @brief Discards the current contents.
 */
void LineSegmentSequence::Clear() {
    segments_.clear();
}

/**
 * @brief Reports the number of stored elements.
 * @return Number of stored elements.
 */
std::size_t LineSegmentSequence::Count() const {
    return segments_.size();
}

/**
 * @brief Adds the supplied elements after the existing data.
 * @param segment Segment.
 * @return True if the requested operation succeeds.
 */
bool LineSegmentSequence::Append(const LineSegment& segment) {
    if (!segment.Valid()) {
        return false;
    }

    /*
     * Segment is valid, so we add it to the segments_ vector.
     */
    segments_.emplace_back(segment);

    /*
     * And return true.
     */
    return true;
}

}
