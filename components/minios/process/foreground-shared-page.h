/**
 * @file foreground-shared-page.h
 * @brief Lifetime metadata for one anonymous page shared across foreground images.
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
     * @brief Number of active and unpublished image slots retaining the frame.
     */
    unsigned references_;
};

}  // namespace XOS::MiniOS::Detail

#endif
