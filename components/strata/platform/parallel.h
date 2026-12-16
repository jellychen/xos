/**
 * @file parallel.h
 * @brief Synchronous CPU work on a host-managed pool.
 */

#ifndef STRATA_PLATFORM_PARALLEL_H
#define STRATA_PLATFORM_PARALLEL_H

#include <cstddef>

#if defined(__APPLE__) && defined(__MACH__)
#include <dispatch/dispatch.h>
#endif

namespace XOS::Strata::Platform {

/**
 * @brief Let callers avoid parallel scratch storage on hosts using the serial fallback.
 */
#if defined(__APPLE__) && defined(__MACH__)
inline constexpr bool kParallelApply = true;
#else
inline constexpr bool kParallelApply = false;
#endif

/**
 * @brief Run independent, nonblocking jobs and join before returning to the caller.
 * @param count Number of zero-based jobs.
 * @param action Borrowed callback. Jobs must never acquire the caller's locks.
 */
template <typename Action>
inline void ParallelApply(std::size_t count, Action& action) noexcept {
#if defined(__APPLE__) && defined(__MACH__)
    dispatch_apply_f(count, DISPATCH_APPLY_AUTO, &action, [](void* context, std::size_t index) {
        (*static_cast<Action*>(context))(index);
    });
#else
    for (std::size_t index = 0; index < count; ++index) {
        action(index);
    }
#endif
}

}

#endif
