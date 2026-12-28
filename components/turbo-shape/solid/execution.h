/**
 * @file execution.h
 * @brief Dispatches independent row ranges through the selected compile-time backend.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_EXECUTION_H
#define TS_SOLID_EXECUTION_H

#include "runtime/work-scope.h"

#include <algorithm>
#include <cstddef>

#if defined(TS_SOLID_ONETBB) && !defined(TS_SERIAL)
#include <common/threading/parallel.h>
#elif !defined(TS_SERIAL)
#include "base/parallel/parallel.h"
#endif

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Assigns exclusively owned contiguous rows and joins before returning.
 * @param count Total row count.
 * @param grain Minimum useful number of consecutive rows per worker.
 * @param visit Synchronous callback accepting the first row and exclusive end.
 */
template <class Visitor>
void ForRows(std::size_t count, std::size_t grain, const Visitor& visit) {
    if (count == 0) {
        return;
    }
    if (count / 2 < grain) {
        visit(0, count);
        return;
    }
#if defined(TS_SERIAL)
    visit(0, count);
#else
    /*
     * Counted polls have a fixed order. A worker must not inherit another task's watch.
     */
    const auto context = WorkScope::Current();
    if (context.token_ && context.token_->CountsPolls()) {
        visit(0, count);
        return;
    }
    const auto run = [&](std::size_t first, std::size_t last) {
        const WorkScope scope(context);
        visit(first, last);
    };
#if defined(TS_SOLID_ONETBB)
    Common::Threading::ParallelForRanges(std::size_t{0}, count, run, {.grain_size_ = grain});
#else
    const auto workers = std::min(count / grain, std::size_t(Base::Concurrency()));
    const auto size    = (count + workers - 1) / workers;
    Base::ParallelFor(workers, 1, [&](std::size_t worker) {
        const auto start = worker * size;
        if (start < count) {
            run(start, std::min(count, start + size));
        }
    });
#endif
#endif
}
}

}

#endif
