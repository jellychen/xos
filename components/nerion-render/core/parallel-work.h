/**
 * @file parallel-work.h
 * @brief Build-time selection of serial or oneTBB scheduling for Nerion host work.
 */

#ifndef NXR_RENDER_CORE_PARALLEL_WORK_H
#define NXR_RENDER_CORE_PARALLEL_WORK_H

#include <cstddef>

#if defined(NXR_RENDER_NERION_PARALLEL)
#include <oneapi/tbb/blocked_range.h>
#include <oneapi/tbb/parallel_for.h>
#include <oneapi/tbb/task_group.h>
#endif

namespace XOS::Nerion::Detail {

/**
 * @brief True when ranges can use the oneTBB scheduler in this build.
 */
inline constexpr bool kParallelWorkEnabled =
#if defined(NXR_RENDER_NERION_PARALLEL)
    true;
#else
    false;
#endif

/**
 * @brief Execute independent index operations and wait for their completion.
 * @details Keep rendering work independent of host task cancellation.
 * @param first Inclusive first index.
 * @param last Exclusive last index.
 * @param work Callable accepting one index.
 */
template <typename Index, typename Work>
void ParallelFor(Index first, Index last, const Work& work) {
#if defined(NXR_RENDER_NERION_PARALLEL)
    oneapi::tbb::task_group_context context{oneapi::tbb::task_group_context::isolated};
    oneapi::tbb::parallel_for(first, last, work, context);
#else
    for (auto index = first; index < last; ++index) {
        work(index);
    }
#endif
}

/**
 * @brief Process contiguous ranges with the same callable in either build.
 * @details Isolate the jobs from host task cancellation so callers can publish complete results.
 * @param first Inclusive first index.
 * @param last Exclusive last index.
 * @param grain Minimum useful scheduling range in the threaded build.
 * @param work Callable accepting an inclusive start and an exclusive end.
 */
template <typename Index, typename Work>
void ParallelForRanges(
    Index                        first,
    Index                        last,
    [[maybe_unused]] std::size_t grain,
    const Work&                  work) {
#if defined(NXR_RENDER_NERION_PARALLEL)
    oneapi::tbb::task_group_context context{oneapi::tbb::task_group_context::isolated};
    oneapi::tbb::parallel_for(
        oneapi::tbb::blocked_range<Index>{first, last, grain},
        [&](const auto& range) { work(range.begin(), range.end()); },
        context);
#else
    work(first, last);
#endif
}

}  // namespace XOS::Nerion::Detail
#endif
