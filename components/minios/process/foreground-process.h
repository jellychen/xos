/**
 * @file foreground-process.h
 * @brief Private state of a single-threaded foreground fork child.
 */

#ifndef MINIOS_PROCESS_FOREGROUND_PROCESS_H
#define MINIOS_PROCESS_FOREGROUND_PROCESS_H

#include "arch/foreground.h"
#include "fs/vfs.h"
#include "process/descriptor-table.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Shares immutable image pages while owning writable frames and descriptor slots.
 */
struct ForegroundProcess {
    /**
     * @brief Zero entries name shared or absent mappings in the original program.
     */
    uintptr_t frames_[kForegroundPageCount];

    /**
     * @brief Independent slots referring to inherited open descriptions.
     */
    DescriptorTable files_;

    /**
     * @brief Directory reference inherited independently of descriptor flags.
     */
    VfsNode working_directory_;
};

}  // namespace XOS::MiniOS::Detail

#endif
