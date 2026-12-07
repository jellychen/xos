/**
 * @file task.h
 * @brief Resources owned by a user process, independent of its threads.
 */

#ifndef MINIOS_PROCESS_TASK_H
#define MINIOS_PROCESS_TASK_H

#include "arch/arm64/mmu.h"
#include "process/descriptor.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief One process slot retaining its exit status until the parent reaps it.
 */
struct Process {
    /**
     * @brief Private user address translations.
     */
    AddressSpace space_;
    /**
     * @brief Process ID or zero for a free slot.
     */
    unsigned id_;
    /**
     * @brief Working directory inode, initially the root directory.
     */
    unsigned working_directory_;
    /**
     * @brief Parent ID or zero when adopted by the kernel.
     */
    unsigned parent_;
    /**
     * @brief waitpid status after exit.
     */
    unsigned status_;
    /**
     * @brief Per-process descriptor references and flags.
     */
    Descriptor descriptors_[kDescriptorCount];
    /**
     * @brief True when all threads and user resources were released.
     */
    bool exited_;
};

}  // namespace XOS::MiniOS::Detail

#endif
