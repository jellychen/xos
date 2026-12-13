/**
 * @file root-run.h
 * @brief Exact contiguous ranges of independently allocated objects.
 */

#ifndef COMPONENTS_MEMORA_ROOT_RUN_H
#define COMPONENTS_MEMORA_ROOT_RUN_H

#include <cstddef>

namespace XOS::Memora::Detail {

struct Span;

/**
 * @brief A batch prefix segment. The batch keeps every cell in this interval alive.
 */
struct RootRun {
    /**
     * @brief Homogeneous span, starting slot and exclusive end in that span.
     */
    Span*       page_;
    std::size_t first_;
    std::size_t end_;
};

}

#endif
