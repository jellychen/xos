/**
 * @file sparse-mask.cc
 * @brief Sparse mask for geometry primitives.
 */

#include "sparse-mask.h"

namespace XOS::TS::Base {

/**
 * @brief Initializes the sparse mask from the supplied parameters.
 * @param initValue Flag controlling init value.
 * @param segmentSize Segment size.
 * @throws std::invalid_argument SegmentSize invalid.
 */
SparseMask::SparseMask(bool initValue, size_t segmentSize)
    : segment_size_(segmentSize), default_value_(initValue) {
    if (segment_size_ <= 0) {
        throw std::invalid_argument("segmentSize invalid");
    }
}

/**
 * @brief Transfers the sparse mask state from another instance.
 * @param other Instance whose contents can be moved.
 */
SparseMask::SparseMask(SparseMask&& other) {
    operator=(std::move(other));
}

/**
 * @brief Replaces the current state by moving from the source instance.
 * @param other Source instance whose state is moved.
 * @return Reference to the updated instance.
 */
SparseMask& SparseMask::operator=(SparseMask&& other) {
    segment_size_  = other.segment_size_;
    default_value_ = other.default_value_;
    bucket_        = std::move(other.bucket_);
    return *this;
}

/**
 * @brief Restores the initial state.
 * @param value Value to store or compare.
 */
void SparseMask::Reset(bool value) {
    default_value_ = value;
    bucket_.clear();
}

/**
 * @brief Stores the supplied sparse mask value.
 * @param index Zero-based element index.
 * @param value Value to store or compare.
 */
void SparseMask::Set(size_t index, bool value) {
    auto i = index / segment_size_;
    if (i >= bucket_.size()) {
        if (default_value_ == value) {
            return;
        } else {
            bucket_.resize(i + 1);
        }
    }

    auto& ref = bucket_[i];
    if (ref.empty()) {
        if (default_value_ == value) {
            return;
        } else {
            ref.resize(segment_size_, default_value_);
        }
    }

    ref[index % segment_size_] = value;
}

/**
 * @brief Retrieves the requested sparse mask value.
 * @param index Zero-based element index.
 * @return True if a matching element was found.
 */
bool SparseMask::Get(size_t index) const {
    auto i = index / segment_size_;
    if (i >= bucket_.size()) {
        return default_value_;
    }

    auto& ref = bucket_[i];
    if (ref.empty()) {
        return default_value_;
    }

    return ref[index % segment_size_];
}

}
