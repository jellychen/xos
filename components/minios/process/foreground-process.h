/**
 * @file foreground-process.h
 * @brief Private state of a single-threaded foreground fork child.
 */

#ifndef MINIOS_PROCESS_FOREGROUND_PROCESS_H
#define MINIOS_PROCESS_FOREGROUND_PROCESS_H

#include "process/foreground-image.h"
#include "process/foreground/job.h"
#include "fs/vfs.h"
#include "process/descriptor-table.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Shares immutable image pages while owning writable frames and descriptor slots.
 */
struct ForegroundProcess {
    /**
     * @brief Current mappings including private pages after successful replacement.
     */
    ForegroundImage image_;

    /**
     * @brief Independent slots referring to inherited open descriptions.
     */
    DescriptorTable files_;

    /**
     * @brief Directory reference inherited independently of descriptor flags.
     */
    VfsNode working_directory_;

    /**
     * @brief Process-wide signal queue, group identity and child status transitions.
     */
    ForegroundJob job_;
};

}  // namespace XOS::MiniOS::Detail

#endif
