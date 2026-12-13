/**
 * @file pp-pragma-table.h
 * @brief Stores pooled pragma key-value strings.
 */

#ifndef TSCC_PP_PRAGMA_TABLE_H
#define TSCC_PP_PRAGMA_TABLE_H

#include "pp-common.h"
#include "pp-pool-map.h"

namespace XOS::TSCC::PP {

/**
 * @brief Stores pooled pragma key-value strings.
 */
class TPragmaTable : public TMap<TString, TString> {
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
};

}  // namespace XOS::TSCC::PP

#endif
