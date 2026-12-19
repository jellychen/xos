/**
 * @file surface-operator-allocations.h
 * @brief Counts ordinary C++ allocation requests inside an isolated single-thread audit driver.
 */

#ifndef TS_TEST_SURFACE_OPERATOR_ALLOCATIONS_H
#define TS_TEST_SURFACE_OPERATOR_ALLOCATIONS_H

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string_view>

namespace {

/**
 * @brief Caller-thread allocation counts. These do not include aligned or direct C allocations.
 */
thread_local size_t requests       = 0;
thread_local size_t requestedBytes = 0;

/**
 * @brief Records one SDK invocation or a batch of independent SDK invocations.
 */
class AllocationProbe final {
public:

    /**
     * @brief Starts immediately before the measured call and its return-value handling.
     * @param entry Stable name of the operator.
     * @param count Number of invocations within this interval.
     */
    AllocationProbe(std::string_view entry, int count) : entry_(entry), count_(count) {
        requests       = 0;
        requestedBytes = 0;
    }

    /**
     * @brief Emits one observation for aggregation outside the benchmark process.
     */
    ~AllocationProbe() {
        std::fprintf(
            stderr,
            "allocation,%.*s,%d,%zu,%zu\n",
            static_cast<int>(entry_.size()),
            entry_.data(),
            count_,
            requests,
            requestedBytes);
    }

private:

    /**
     * @brief Operation identifier and invocation count.
     */
    std::string_view entry_;
    int              count_;
};

}

/**
 * @brief Counts one ordinary allocation in this standalone driver.
 * @param size Requested bytes before allocator rounding.
 * @return Uninitialized storage.
 * @throws std::bad_alloc When no memory is available.
 */
void* operator new(std::size_t size) {
    ++requests;
    requestedBytes += size;
    if (auto* pointer = std::malloc(size ? size : 1)) {
        return pointer;
    }
    throw std::bad_alloc();
}

/**
 * @brief Counts an ordinary array allocation.
 * @param size Number of bytes including any array overhead.
 * @return Uninitialized storage.
 */
void* operator new[](std::size_t size) {
    return ::operator new(size);
}

/**
 * @brief Releases a single allocation.
 * @param pointer Address of the allocation.
 */
void operator delete(void* pointer) noexcept {
    std::free(pointer);
}

/**
 * @brief Releases array storage.
 * @param pointer Address of the allocation.
 */
void operator delete[](void* pointer) noexcept {
    std::free(pointer);
}

/**
 * @brief Releases a sized allocation.
 * @param pointer Address of the allocation.
 */
void operator delete(void* pointer, std::size_t) noexcept {
    std::free(pointer);
}

/**
 * @brief Releases sized array storage.
 * @param pointer Address of the allocation.
 */
void operator delete[](void* pointer, std::size_t) noexcept {
    std::free(pointer);
}

#endif
