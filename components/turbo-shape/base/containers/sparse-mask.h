/**
 * @file sparse-mask.h
 * @brief Sparse mask for geometry primitives.
 */

#ifndef TS_BASE_CONTAINERS_SPARSE_MASK_H
#define TS_BASE_CONTAINERS_SPARSE_MASK_H

#include "base/require.h"
#include "noncopyable.h"

namespace XOS::TS::Base {

/**
 * @brief Sparse mask for geometry.
 */
class SparseMask final : public Noncopyable {
public:

    /**
     * @brief Initializes the sparse mask from the supplied parameters.
     * @param initValue Flag controlling init value.
     * @param segmentSize Segment size.
     */
    SparseMask(bool initValue = false, size_t segmentSize = 1024);

    /**
     * @brief Transfers the sparse mask state from another instance.
     * @param other Instance whose contents can be moved.
     */
    SparseMask(SparseMask&& other);

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    SparseMask& operator=(SparseMask&& other);

    /**
     * @brief Restores the initial state.
     * @param value Value to store or compare.
     */
    void Reset(bool value);

    /**
     * @brief Stores the supplied sparse mask value.
     * @param index Zero-based element index.
     * @param value Value to store or compare.
     */
    void Set(size_t index, bool value);

    /**
     * @brief Retrieves the requested sparse mask value.
     * @param index Zero-based element index.
     * @return True if a matching element was found.
     */
    bool Get(size_t index) const;

private:

    /**
     * @brief Segment size.
     */
    size_t segment_size_ = 4096;

    /**
     * @brief Flag controlling default value.
     */
    bool default_value_;

    /**
     * @brief Bucket in storage order.
     */
    std::vector<std::vector<bool>> bucket_;
};

}

#endif
