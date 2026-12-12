/**
 * @file ir-arena-cleanup.h
 * @brief Records destruction for arena objects with owning semantic payload.
 */

#ifndef GLSL_IR_ARENA_CLEANUP_H
#define GLSL_IR_ARENA_CLEANUP_H

namespace GLSL {

/**
 * @brief One reverse-order destruction entry, stored in the arena itself.
 */
struct IrArenaCleanup {
    /**
     * @brief Borrowed address of one live concrete object.
     */
    void* address_;

    /**
     * @brief Concrete destructor, without freeing its arena storage.
     */
    void (*destroy_)(void*) noexcept;
};

}

#endif
