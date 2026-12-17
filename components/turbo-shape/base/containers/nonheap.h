/**
 * @file nonheap.h
 * @brief Nonheap for geometry primitives.
 */

#ifndef TS_BASE_CONTAINERS_NONHEAP_H
#define TS_BASE_CONTAINERS_NONHEAP_H

#include "base/require.h"

namespace XOS::TS::Base {

/**
 * @brief Nonheap for geometry.
 */
class Nonheap {
public:

    /**
     * @brief Initializes the nonheap with its default state.
     */
    Nonheap() = default;

private:

    /**
     * @brief Evaluates the new operation.
     * @return Borrowed pointer to the operation, valid while its owner retains the storage.
     */
    void* operator new(size_t) noexcept {
        return nullptr;
    }

    /**
     * @brief Evaluates the new[] operation.
     * @return Borrowed pointer to the operation, valid while its owner retains the storage.
     */
    void* operator new[](size_t) noexcept {
        return nullptr;
    }

    /**
     * @brief Evaluates the delete operation.
     */
    void operator delete(void*) {
    }

    /**
     * @brief Evaluates the delete[] operation.
     */
    void operator delete[](void*) {
    }
};

}

#endif
