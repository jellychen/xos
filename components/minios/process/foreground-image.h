/**
 * @file foreground-image.h
 * @brief Per-process address window for the native foreground loader.
 */

#ifndef MINIOS_PROCESS_FOREGROUND_IMAGE_H
#define MINIOS_PROCESS_FOREGROUND_IMAGE_H

#include "arch/foreground.h"
#include "process/foreground-shared-page.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Describes a live or unpublished image. The initial program may borrow static frames.
 */
struct ForegroundImage {
    /**
     * @brief Supervisor page addresses indexed by user page, zero for unmapped guards.
     */
    uintptr_t frames_[kForegroundPageCount];

    /**
     * @brief Store permission for each populated page. Code lies below the fixed data base.
     */
    bool writable_[kForegroundPageCount];

    /**
     * @brief User-created private mappings eligible for protection changes and removal.
     */
    bool anonymous_[kForegroundPageCount];

    /**
     * @brief Shared frame owner, null for private mappings and program storage.
     */
    ForegroundSharedPage* shared_[kForegroundPageCount];

    /**
     * @brief Retained frames with no user translation while protection is disabled.
     */
    bool hidden_[kForegroundPageCount];

    /**
     * @brief Unmapped worker guard slots unavailable to anonymous allocations.
     */
    bool guard_[kForegroundPageCount];
};

}  // namespace XOS::MiniOS::Detail

#endif
