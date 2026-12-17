/**
 * @file accumulate-normal.cc
 * @brief Accumulate normal for geometry primitives.
 */

#include "accumulate-normal.h"

namespace XOS::TS::Math3D {

/**
 * @brief Checks whether the accumulate normal contains no elements.
 * @return True when the active range is empty.
 */
bool AccumulateNormal::Empty() const {
    return 0 == count_;
}

/**
 * @brief Accesses the contiguous element storage.
 * @return Borrowed data reference, valid while the underlying storage is unchanged.
 */
const glm::vec3& AccumulateNormal::Data() const {
    return normal_;
}

/**
 * @brief Returns an iterator to the first element.
 */
void AccumulateNormal::Begin() {
    normal_ = glm::vec3(0, 0, 0);
}

/**
 * @brief Stores the supplied entry for later retrieval.
 * @param normal Normal direction in model space.
 * @param normalize Flag controlling normalize.
 */
void AccumulateNormal::Put(const glm::vec3& normal, bool normalize) {
    auto t0 = 1.0f / ((float)count_ + 1);
    auto t1 = (float)count_ * t0;
    if (normalize) {
        normal_ = normal_ * t1 + glm::normalize(normal) * t0;
    } else {
        normal_ = normal_ * t1 + normal * t0;
    }
    count_++;
}

/**
 * @brief Completes the current accumulate normal operation.
 */
void AccumulateNormal::End() {
    if (count_ == 0) {
        return;
    }

    auto len = glm::length(normal_);
    if (XOS::TS::Base::IsZero(len)) {
        count_ = 0;
        return;
    }

    const auto t = 1.0f / len;

    normal_.x *= t;
    normal_.y *= t;
    normal_.z *= t;
}

}
