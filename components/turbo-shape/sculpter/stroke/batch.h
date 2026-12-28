/**
 * @file batch.h
 * @brief Schedule independent samples on the host pool or the standalone geometry pool.
 */
#ifndef TS_SCULPTER_STROKE_BATCH_H
#define TS_SCULPTER_STROKE_BATCH_H

#ifdef TS_SCULPT_USE_COMMON
#include "common/threading/parallel.h"
#else
#include "base/parallel/parallel.h"
#endif

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Complete all independent entries before the next brush stage.
 * @param count Number of entries.
 * @param grain Minimum work per range.
 * @param body Synchronous per-index operation.
 */
template <class Function>
void SculptFor(size_t count, size_t grain, const Function& body) {
#ifdef TS_SCULPT_USE_COMMON
    Common::Threading::ParallelFor(size_t{0}, count, body, {.grain_size_ = grain});
#else
    Base::ParallelFor(count, grain, body);
#endif
}

}
#endif
