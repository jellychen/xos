/**
 * @file pp-pool-vector.h
 * @brief Stores a standard vector using storage from a selected thread pool.
 */

#ifndef TSCC_PP_POOL_VECTOR_H
#define TSCC_PP_POOL_VECTOR_H

#include "pp-common.h"

namespace XOS::TSCC::PP {

/**
 * @brief Stores a standard vector using storage from a selected thread pool.
 * @tparam T Stored element type.
 */
template <class T>
class TVector : public std::vector<T, PoolAllocator<T>> {
public:

    /**
     * @brief Allocates object storage from the active thread pool.
     *
     * @param size Required object or array storage size in bytes.
     * @return Pool-owned storage valid until the corresponding pool scope is reclaimed.
     */
    void* operator new(size_t size) {
        return GetThreadPoolAllocator().Allocate(size);
    }

    /**
     * @brief Returns the supplied placement address without allocating.
     *
     * @param size Required object or array storage size in bytes; ignored by placement allocation.
     * @param address Placement address supplied by the caller; returned unchanged without
     * allocating.
     * @return The unchanged caller-provided placement address.
     */
    void* operator new(size_t size, void* address) {
        return address;
    }

    /**
     * @brief Leaves storage reclamation to the enclosing pool scope; individual deletion is a
     * no-op.
     *
     * @param memory Pointer accepted for allocator compatibility; no individual storage is
     * reclaimed.
     */
    void operator delete(void* memory) {
    }

    /**
     * @brief Leaves storage reclamation to the enclosing pool scope; individual deletion is a
     * no-op.
     *
     * @param memory Pointer accepted for allocator compatibility; no individual storage is
     * reclaimed.
     * @param address Placement address accepted for the matching placement-delete signature;
     * ignored.
     */
    void operator delete(void* memory, void* address) {
    }

    /**
     * @brief Allocates object storage from the active thread pool.
     *
     * @param size Required object or array storage size in bytes.
     * @return Pool-owned storage valid until the corresponding pool scope is reclaimed.
     */
    void* operator new[](size_t size) {
        return GetThreadPoolAllocator().Allocate(size);
    }

    /**
     * @brief Returns the supplied placement address without allocating.
     *
     * @param size Required object or array storage size in bytes; ignored by placement allocation.
     * @param address Placement address supplied by the caller; returned unchanged without
     * allocating.
     * @return The unchanged caller-provided placement address.
     */
    void* operator new[](size_t size, void* address) {
        return address;
    }

    /**
     * @brief Leaves storage reclamation to the enclosing pool scope; individual deletion is a
     * no-op.
     *
     * @param memory Pointer accepted for allocator compatibility; no individual storage is
     * reclaimed.
     */
    void operator delete[](void* memory) {
    }

    /**
     * @brief Leaves storage reclamation to the enclosing pool scope; individual deletion is a
     * no-op.
     *
     * @param memory Pointer accepted for allocator compatibility; no individual storage is
     * reclaimed.
     * @param address Placement address accepted for the matching placement-delete signature;
     * ignored.
     */
    void operator delete[](void* memory, void* address) {
    }

    /**
     * @brief Unsigned count of elements or bytes accepted by the allocator or container.
     */
    typedef typename std::vector<T, PoolAllocator<T>>::size_type size_type;

    /**
     * @brief Initializes empty TVector state.
     */
    TVector() : std::vector<T, PoolAllocator<T>>() {
    }

    /**
     * @brief Constructs a pool-backed vector with the requested allocator, size or fill value.
     *
     * @param a Borrowed pool or allocator whose backing pool is shared; it must outlive this
     * adapter and its allocations.
     */
    TVector(const PoolAllocator<T>& a) : std::vector<T, PoolAllocator<T>>(a) {
    }

    /**
     * @brief Constructs a pool-backed vector with the requested allocator, size or fill value.
     *
     * @param i Initial element count; the vector default-constructs or copies this many elements.
     */
    TVector(size_type i) : std::vector<T, PoolAllocator<T>>(i) {
    }

    /**
     * @brief Constructs a pool-backed vector with the requested allocator, size or fill value.
     *
     * @param i Initial element count; the vector default-constructs or copies this many elements.
     * @param val Value copied into newly constructed elements.
     */
    TVector(size_type i, const T& val) : std::vector<T, PoolAllocator<T>>(i, val) {
    }
};

}  // namespace XOS::TSCC::PP

#endif
