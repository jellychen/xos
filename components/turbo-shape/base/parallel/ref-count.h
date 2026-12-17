/**
 * @file ref-count.h
 * @brief Manages atomic ownership counts and detects the final release.
 */

#ifndef TS_BASE_PARALLEL_REF_COUNT_H
#define TS_BASE_PARALLEL_REF_COUNT_H

#include "base/require.h"
#include "base/containers/noncopyable.h"

namespace XOS::TS::Base::Concurrence {

/**
 * @brief Manages atomic ownership counts and detects the final release.
 */
class RefCountAtomic final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the ref count atomic with its default state.
     */
    constexpr RefCountAtomic() : ref_count_(0) {
    }

    /**
     * @brief Initializes the ref count atomic from the supplied parameters.
     * @param initialValue Initial value.
     */
    explicit constexpr RefCountAtomic(int initialValue) : ref_count_(initialValue) {
    }

    /**
     * @brief Increment a reference count. Returns the previous value of the count.
     * @return Increment.
     */
    int Increment() {
        return Increment(1);
    }

    /**
     * @brief Increment a reference count by "increment", which must exceed 0. Returns the previous
     * value of the count.
     * @param increment Increment.
     * @return Increment.
     */
    int Increment(int increment) {
        return ref_count_.fetch_add(increment, std::memory_order_relaxed);
    }

    /**
     * @brief Decrement a reference count, and return whether the result is non-zero. Insert
     * barriers to ensure that state written before the reference count became zero will be visible
     * to a thread that has just made the count zero.
     * @return True if the requested operation succeeds.
     */
    bool Decrement() {
        /*
         * Unless the result is 1 (i.e., the ref count did indeed reach zero). However, there are
         * toolchain issues that make that not work as well at present (notably TSAN doesn't like
         * it).
         */
        return ref_count_.fetch_sub(1, std::memory_order_acq_rel) != 1;
    }

    /**
     * @brief In the conventional way, a refrerence count of 1 implies that the current thread owns
     * the reference and no other thread shares it. This call performs the test for a reference
     * count of one, and performs the memory barrier needed for the owning thread to act on the
     * object, knowing that it has exclusive access to the object.
     * @return True when the ref count atomic is one.
     */
    bool IsOne() const {
        return ref_count_.load(std::memory_order_acquire) == 1;
    }

    /**
     * @brief Referencing counting, the object will be destroyed, so the reference count should
     * never be zero. Hence this is generally used for a debug check.
     * @return True when the ref count atomic is zero.
     */
    bool IsZero() const {
        return ref_count_.load(std::memory_order_acquire) == 0;
    }

    /**
     * @brief Returns the current reference count (with no barriers).
     * @return Subtle ref count for debug.
     */
    int SubtleRefCountForDebug() const {
        return ref_count_.load(std::memory_order_relaxed);
    }

private:

    /**
     * @brief Number of ref entries.
     */
    std::atomic_int ref_count_;
};

}

#endif
