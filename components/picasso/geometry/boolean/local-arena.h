/**
 * @file local-arena.h
 * @brief Keep small graph allocations on the stack before growing on the heap.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_LOCAL_ARENA_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_LOCAL_ARENA_H

#include "arena.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Begin graph allocation in inline storage before growing into owned blocks.
 */
template <size_t N>
class LocalArena final : public Arena {
    /**
     * @brief Inline bytes available before the first heap allocation.
     */
    alignas(std::max_align_t) std::byte storage_[N];

public:

    /**
     * @brief Use the inline block for the first allocations.
     * @param capacity Initial allocation size in bytes.
     */
    explicit LocalArena(size_t capacity = N) : Arena(capacity) {
        next_ = storage_;
        left_ = N;
    }
};

}

#endif
