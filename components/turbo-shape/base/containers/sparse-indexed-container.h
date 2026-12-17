/**
 * @file sparse-indexed-container.h
 * @brief Sparse indexed container for geometry primitives.
 */

#ifndef TS_BASE_CONTAINERS_SPARSE_INDEXED_CONTAINER_H
#define TS_BASE_CONTAINERS_SPARSE_INDEXED_CONTAINER_H

#include "base/require.h"
#include "noncopyable.h"

namespace XOS::TS::Base {

/**
 * @brief Sparse indexed container for geometry.
 */
template <class T, size_t SegmentSize = 64>
class SparseIndexedContainer final : public Noncopyable {
    static_assert(SegmentSize > 0, "segment_size must > 0");

public:

    /**
     * @brief Initializes the sparse indexed container with its default state.
     */
    SparseIndexedContainer() = default;

    /**
     * @brief Transfers the sparse indexed container state from another instance.
     * @param other Instance whose contents can be moved.
     */
    SparseIndexedContainer(SparseIndexedContainer&& other) {
        operator=(std::move(other));
    }

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    SparseIndexedContainer& operator=(SparseIndexedContainer&& other) {
        bucket_ = std::move(other.bucket_);
        return *this;
    }

    /**
     * @brief Discards the current contents.
     */
    void Clear() {
        bucket_.clear();
    }

    /**
     * @brief Checks whether the specified entry is present.
     * @param index Zero-based element index.
     * @return True if the requested operation succeeds.
     */
    bool Has(size_t index) const {
        auto i = index / SegmentSize;
        if (i >= bucket_.size()) {
            return false;
        }

        auto& ref = bucket_[i];
        if (ref.empty()) {
            return false;
        }

        return ref[index % SegmentSize].has_value();
    }

    /**
     * @brief Retrieves the requested sparse indexed container value.
     * @param index Zero-based element index.
     * @return Borrowed get reference, valid while the underlying storage is unchanged.
     */
    const T& Get(size_t index) const {
        return const_cast<SparseIndexedContainer*>(this)->Get(index);
    }

    /**
     * @brief Retrieves the requested sparse indexed container value.
     * @param index Zero-based element index.
     * @return Borrowed get reference, valid while the underlying storage is unchanged.
     * @throws std::invalid_argument Index out of range - sic 01.
     */
    T& Get(size_t index) {
        auto i = index / SegmentSize;
        if (i >= bucket_.size()) {
            throw std::invalid_argument("index out of range - sic 01");
        }

        auto& ref = bucket_[i];
        if (ref.empty()) {
            throw std::invalid_argument("index has no value - sic 02");
        }

        auto& optional = ref[index % SegmentSize];
        if (!optional.has_value()) {
            throw std::invalid_argument("index has no value - sic 03");
        }

        return optional.value();
    }

    /**
     * @brief Stores the supplied sparse indexed container value.
     * @param index Zero-based element index.
     * @param value Value to store or compare.
     */
    void Set(size_t index, const T& value) {
        auto i = index / SegmentSize;
        if (i >= bucket_.size()) {
            bucket_.resize(i + 1);
        }

        auto& ref = bucket_[i];
        if (ref.empty()) {
            ref.resize(SegmentSize);
        }

        ref[index % SegmentSize].emplace(value);
    }

    /**
     * @brief Stores the supplied sparse indexed container value.
     * @param index Zero-based element index.
     * @param value Value to store or compare.
     */
    void Set(size_t index, T&& value) {
        auto i = index / SegmentSize;
        if (i >= bucket_.size()) {
            bucket_.resize(i + 1);
        }

        auto& ref = bucket_[i];
        if (ref.empty()) {
            ref.resize(SegmentSize);
        }

        ref[index % SegmentSize].emplace(value);
    }

private:

    /**
     * @brief Bucket in storage order.
     */
    std::vector<std::vector<std::optional<T>>> bucket_;
};

}

#endif
