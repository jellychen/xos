/**
 * @file accumulate-position.cc
 * @brief Accumulate position for geometry primitives.
 */

#include "accumulate-position.h"

namespace XOS::TS::Math3D {

/**
 * @brief Checks whether the accumulate position contains no elements.
 * @return True when the active range is empty.
 */
bool AccumulatePosition::Empty() const {
    return 0 == count_;
}

/**
 * @brief Accesses the contiguous element storage.
 * @return Borrowed data reference, valid while the underlying storage is unchanged.
 */
const glm::vec3& AccumulatePosition::Data() const {
    return position_;
}

/**
 * @brief Returns an iterator to the first element.
 */
void AccumulatePosition::Begin() {
    position_ = glm::vec3(0, 0, 0);
}

/**
 * @brief Stores the supplied entry for later retrieval.
 * @param position Position in model coordinates.
 */
void AccumulatePosition::Put(const glm::vec3& position) {
    auto t0   = 1.0f / ((float)count_ + 1);
    auto t1   = (float)count_ * t0;
    position_ = position_ * t1 + position * t0;
    count_++;
}

/**
 * @brief Completes the current accumulate position operation.
 */
void AccumulatePosition::End() {
}

}
