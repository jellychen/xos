/**
 * @file segments-container.h
 * @brief Segments container for geometry primitives.
 */

#ifndef TS_BASE_CONTAINERS_SEGMENTS_CONTAINER_H
#define TS_BASE_CONTAINERS_SEGMENTS_CONTAINER_H

#include "base/require.h"
#include "noncopyable.h"

namespace XOS::TS::Base {

/**
 * @brief Segments container for geometry.
 */
template <class T, size_t SegmentSize = 64>
class SegmentsContainer final : public Noncopyable {
    static_assert(SegmentSize > 0, "segment_size must > 0");

public:

    /**
     * @brief Initializes the segments container with its default state.
     */
    SegmentsContainer() = default;

    /**
     * @brief Transfers the segments container state from another instance.
     * @param other Instance whose contents can be moved.
     */
    SegmentsContainer(SegmentsContainer&& other) {
        operator=(std::move(other));
    }

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    SegmentsContainer& operator=(SegmentsContainer&& other) {
        size_       = other.size_;
        other.size_ = 0;
        bucket_     = std::move(other.bucket_);
        return *this;
    }

    /**
     * @brief Checks whether the segments container contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const {
        return 0 == size_;
    }

    /**
     * @brief Discards the current contents.
     */
    void Clear() {
        size_ = 0;
        bucket_.clear();
    }

    /**
     * @brief Reports the size of the segments container.
     * @return Current number of elements.
     */
    size_t Size() const {
        return size_;
    }

    /**
     * @brief Appends a new element at the end of the sequence.
     * @param data Underlying values or storage.
     */
    void PushBack(const T& data) {
        Enlarge();
        bucket_.back().push_back(data);
        size_++;
    }

    /**
     * @brief Performs the emplace back step for geometry.
     * @param data Underlying values or storage.
     */
    void EmplaceBack(const T& data) {
        Enlarge();
        bucket_.back().emplace_back(data);
        size_++;
    }

    /**
     * @brief Performs the emplace back step for geometry.
     * @param data Underlying values or storage.
     */
    void EmplaceBack(T&& data) {
        Enlarge();
        bucket_.back().emplace_back(std::move(data));
        size_++;
    }

    /**
     * @brief Retrieves the requested segments container value.
     * @param index Zero-based element index.
     * @return Borrowed get reference, valid while the underlying storage is unchanged.
     * @throws std::out_of_range I out of range.
     */
    const T& Get(size_t index) const {
        if (index >= size_) {
            throw std::out_of_range("i out of range");
        }
        auto i = index / SegmentSize;
        auto j = index % SegmentSize;
        return bucket_[i][j];
    }

    /**
     * @brief Stores the supplied segments container value.
     * @param index Zero-based element index.
     * @param data Underlying values or storage.
     * @throws std::out_of_range I out of range.
     */
    void Set(size_t index, const T& data) {
        if (index >= size_) {
            throw std::out_of_range("i out of range");
        }
        auto i        = index / SegmentSize;
        auto j        = index % SegmentSize;
        bucket_[i][j] = data;
    }

    /**
     * @brief Performs the emplace step for geometry.
     * @param index Zero-based element index.
     * @param data Underlying values or storage.
     * @throws std::out_of_range I out of range.
     */
    void Emplace(size_t index, T&& data) {
        if (index >= size_) {
            throw std::out_of_range("i out of range");
        }
        auto i        = index / SegmentSize;
        auto j        = index % SegmentSize;
        bucket_[i][j] = std::move(data);
    }

private:

    /**
     * @brief Performs the enlarge step for geometry.
     */
    void Enlarge() {
        if (bucket_.empty() || bucket_.back().size() == SegmentSize) {
            bucket_.emplace_back();
            bucket_.back().reserve(SegmentSize);
        }
    }

    /**
     * @brief Number of active elements.
     */
    size_t size_ = 0;

    /**
     * @brief Bucket in storage order.
     */
    std::vector<std::vector<T>> bucket_;
};

}

#endif
