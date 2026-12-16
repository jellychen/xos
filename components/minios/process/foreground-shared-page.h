/**
 * @file foreground-shared-page.h
 * @brief Lifetime metadata for one physical page shared across foreground images.
 */

#ifndef MINIOS_PROCESS_FOREGROUND_SHARED_PAGE_H
#define MINIOS_PROCESS_FOREGROUND_SHARED_PAGE_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Trap-owner bookkeeping kept separate from the entire user-visible frame.
 */
struct ForegroundSharedPage {
    /**
     * @brief Unique identity for parked word waits, independent of frame recycling.
     */
    uint64_t identity_;

    /**
     * @brief Total references held by image slots and an optional named object.
     */
    unsigned references_;

    /**
     * @brief Supervisor address of the zero-initialized storage.
     */
    uintptr_t frame_;

    /**
     * @brief Next page in a named object, null for anonymous or detached pages.
     */
    ForegroundSharedPage* next_;
};

}  // namespace XOS::MiniOS::Detail

#endif
