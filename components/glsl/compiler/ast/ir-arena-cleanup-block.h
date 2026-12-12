/**
 * @file ir-arena-cleanup-block.h
 * @brief Groups arena cleanup entries into a contiguous stack.
 */

#ifndef GLSL_IR_ARENA_CLEANUP_BLOCK_H
#define GLSL_IR_ARENA_CLEANUP_BLOCK_H

#include <cstddef>
#include "ir-arena-cleanup.h"

namespace GLSL {

/**
 * @brief One batch of fully constructed objects, allocated in the same pages as the AST.
 */
struct IrArenaCleanupBlock {
    /**
     * @brief Number of entries per block.
     */
    static constexpr std::size_t CAPACITY = 64;

    /**
     * @brief Opens an empty block linked to the previous batch.
     * @param previous Older entries that will be destroyed after this block.
     */
    explicit IrArenaCleanupBlock(IrArenaCleanupBlock* previous) noexcept : previous_(previous) {
    }

    /**
     * @brief Previous block or null when this is the oldest batch.
     */
    IrArenaCleanupBlock* previous_;

    /**
     * @brief Number of populated entries; only this prefix is initialized.
     */
    std::size_t size_ = 0;

    /**
     * @brief Object addresses and their destructors in construction completion order.
     */
    IrArenaCleanup entries_[CAPACITY];
};

}

#endif
