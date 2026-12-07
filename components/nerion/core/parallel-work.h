/**
 * @file parallel-work.h
 * @brief Build-time selection of serial or oneTBB scheduling for Nerion host work.
 */

#ifndef NXR_CORE_PARALLEL_WORK_H
#define NXR_CORE_PARALLEL_WORK_H

#include <algorithm>
#include <cstddef>

#if defined(NXR_NERION_PARALLEL)
#include <oneapi/tbb/blocked_range.h>
#include <oneapi/tbb/parallel_for.h>
#include <oneapi/tbb/parallel_sort.h>
#endif

namespace XOS::Nerion::Detail {

/**
 * @brief Execute independent index operations and wait for their completion.
 * @param first Inclusive first index.
 * @param last Exclusive last index.
 * @param work Callable accepting one index.
 */
template <typename Index, typename Work>
void ParallelFor(Index first, Index last, const Work& work) {
#if defined(NXR_NERION_PARALLEL)
    oneapi::tbb::parallel_for(first, last, work);
#else
    for (auto index = first; index < last; ++index) {
        work(index);
    }
#endif
}

/**
 * @brief Process contiguous ranges with the same callable in either build.
 * @param first Inclusive first index.
 * @param last Exclusive last index.
 * @param grain Minimum useful scheduling range in the threaded build.
 * @param work Callable accepting an inclusive start and an exclusive end.
 */
template <typename Index, typename Work>
void ParallelForRanges(Index first, Index last, [[maybe_unused]] std::size_t grain, const Work& work) {
#if defined(NXR_NERION_PARALLEL)
    oneapi::tbb::parallel_for(oneapi::tbb::blocked_range<Index>{first, last, grain},
        [&](const auto& range) { work(range.begin(), range.end()); });
#else
    work(first, last);
#endif
}

/**
 * @brief Sort in place using oneTBB when the range is large enough to benefit.
 * @param first First random-access iterator.
 * @param last Past-the-end random-access iterator.
 */
template <typename Iterator>
void ParallelSort(Iterator first, Iterator last) {
#if defined(NXR_NERION_PARALLEL)
    if (last - first >= 16384) {
        oneapi::tbb::parallel_sort(first, last);
        return;
    }
#endif
    std::sort(first, last);
}

}  // namespace XOS::Nerion::Detail
#endif
