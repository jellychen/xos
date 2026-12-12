/**
 * @file ir-arena-page.h
 * @brief Defines an aligned page header followed immediately by arena storage.
 */

#ifndef GLSL_IR_ARENA_PAGE_H
#define GLSL_IR_ARENA_PAGE_H

#include <cstddef>

namespace GLSL {

/**
 * @brief One ordinary allocation with a stable payload and intrusive reuse link.
 */
struct alignas(std::max_align_t) IrArenaPage {
    /**
     * @brief Next page in reusable allocation order.
     */
    IrArenaPage* next_ = nullptr;

    /**
     * @brief Number of writable bytes following this header.
     */
    std::size_t capacity_ = 0;
};

}

#endif
