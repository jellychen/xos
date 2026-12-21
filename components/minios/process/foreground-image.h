/**
 * @file foreground-image.h
 * @brief Per-process address window for the native foreground loader.
 */

#ifndef MINIOS_PROCESS_FOREGROUND_IMAGE_H
#define MINIOS_PROCESS_FOREGROUND_IMAGE_H

#include "arch/foreground.h"
#include "process/foreground-shared-page.h"

namespace XOS::MiniOS::Detail {

struct ForegroundMemoryView;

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
     * @brief One non-inherited residency guarantee per virtual page, including program data.
     */
    uint32_t locked_;

    /**
     * @brief Private anonymous mappings counted against the data segment limit.
     */
    uint32_t anonymous_;

    /**
     * @brief User-created mappings eligible for protection changes and removal.
     */
    bool mapped_[kForegroundPageCount];

    /**
     * @brief Shared views opened read-only cannot acquire write access via mprotect.
     */
    bool read_only_[kForegroundPageCount];

    /**
     * @brief Shared frame owner, null for private mappings and program storage.
     */
    ForegroundSharedPage* shared_[kForegroundPageCount];

#if MINIOS_MODULE_named_semaphore
    /**
     * @brief Local named semaphore opens per shared slot, copied by fork and cleared on release.
     */
    unsigned semaphore_opens_[kForegroundPageCount];
#endif

#if MINIOS_MODULE_named_memory
    /**
     * @brief Named backing reservations survive removal of their physical frames.
     */
    ForegroundMemoryView* views_[kForegroundPageCount];
#endif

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
