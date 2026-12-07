/**
 * @file barrier-closure.h
 * @brief Invokes a completion closure after a fixed number of arrivals.
 */

#ifndef COMMON_FUNCTIONAL_BARRIER_CLOSURE_H
#define COMMON_FUNCTIONAL_BARRIER_CLOSURE_H

#include "once-callback.h"
#include "repeating-callback.h"

#include <cstddef>

namespace XOS::Common {

/**
 * @brief Complete once all participants have called the same barrier.
 * @param count Number of arrivals. Zero invokes completion immediately on the caller.
 * @param done Nonempty closure run on the final arriving thread.
 * @return A copyable arrival closure with shared, thread-safe state.
 * @details Effects before each arrival are visible to completion. Extra arrivals violate the
 *          checked contract. Dropping all handles before completion releases its captures.
 * @throws std::bad_alloc If callback storage cannot be allocated.
 * @throws Any exception from completion when count is zero.
 */
[[nodiscard]] RepeatingCallback<void()> BarrierClosure(
    std::size_t          count,
    OnceCallback<void()> done);

}  // namespace XOS::Common

#endif  // COMMON_FUNCTIONAL_BARRIER_CLOSURE_H
