/**
 * @file parallel-options.h
 * @brief Configures synchronous parallel algorithms.
 */

#ifndef COMMON_THREADING_PARALLEL_OPTIONS_H
#define COMMON_THREADING_PARALLEL_OPTIONS_H

#include <cstddef>

namespace XOS::Common::Threading {

/**
 * @brief Scheduling options for an individual parallel operation.
 */
struct ParallelOptions {
    /**
     * @brief Positive grain size, measured in indices, elements, or tasks.
     *
     * Ranges of this size or smaller run without splitting. The backend chooses
     * the sizes of the chunks when it splits larger ranges.
     */
    std::size_t grain_size_ = 1;

    /**
     * @brief Maximum threads in the operation's oneTBB arena, including its caller.
     *
     * Zero uses the ambient scheduler and one runs directly on the calling thread.
     * Explicit limits must fit in an int, as required by oneTBB.
     */
    std::size_t max_concurrency_ = 0;
};

}  // namespace XOS::Common::Threading

#endif  // COMMON_THREADING_PARALLEL_OPTIONS_H
