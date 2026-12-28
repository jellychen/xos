/**
 * @file parallel.cc
 * @brief Dispatches synchronous parallel work through oneTBB or the calling thread.
 */

#include "parallel.h"

#include <limits>

#ifdef COMMON_HAS_ONETBB
#include <oneapi/tbb/blocked_range.h>
#include <oneapi/tbb/parallel_for.h>
#include <oneapi/tbb/task_arena.h>
#endif

namespace XOS::Common::Threading {

/**
 * @brief Reports which backend is compiled into this library.
 */
bool HasOneTbb() noexcept {
#ifdef COMMON_HAS_ONETBB
    return true;
#else
    return false;
#endif
}

/**
 * @brief Keep outer tasks from re-entering a pending initializer on its own worker.
 * @param work Nested computation, borrowed for this call.
 */
void RunIsolated(const std::function<void()>& work) {
#ifdef COMMON_HAS_ONETBB
    oneapi::tbb::this_task_arena::isolate(work);
#else
    work();
#endif
}

namespace Detail {

/**
 * @brief Runs index chunks with the requested scheduling limits and joins their work.
 * @param count Number of indices in the interval.
 * @param options Positive grain size and optional maximum arena concurrency.
 * @param context Borrowed state kept alive by the public algorithm until completion.
 * @param invoke Callback for a half-open chunk.
 */
void RunParallelRanges(
    std::size_t            count,
    const ParallelOptions& options,
    const void*            context,
    void (*invoke)(const void*, std::size_t, std::size_t)) {
    if (options.grain_size_ == 0) {
        throw std::invalid_argument("parallel grain size must be positive");
    }
    if (options.max_concurrency_ > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw std::invalid_argument("parallel concurrency limit exceeds INT_MAX");
    }

#ifdef COMMON_HAS_ONETBB
    // Avoid scheduler overhead when the operation cannot split or requests serial execution.
    if (count > options.grain_size_ && options.max_concurrency_ != 1) {
        const auto run = [&] {
            using Range = oneapi::tbb::blocked_range<std::size_t>;
            oneapi::tbb::parallel_for(
                Range{0, count, options.grain_size_},
                [&](const Range& range) { invoke(context, range.begin(), range.end()); });
        };
        if (options.max_concurrency_ == 0) {
            run();
        } else {
            // A local arena leaves the concurrency of unrelated operations unchanged.
            oneapi::tbb::task_arena arena(static_cast<int>(options.max_concurrency_));
            arena.execute(run);
        }
        return;
    }
#endif

    invoke(context, 0, count);
}

}  // namespace Detail

}  // namespace XOS::Common::Threading
