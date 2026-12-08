/**
 * @file task.h
 * @brief Resources owned by a user process, independent of its threads.
 */

#ifndef MINIOS_PROCESS_TASK_H
#define MINIOS_PROCESS_TASK_H

#include "abi/signal.h"
#include "arch/arm64/mmu.h"
#include "process/signal-queue.h"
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
     * @brief Process group ID.
     */
    unsigned group_;
    /**
     * @brief Session ID.
     */
    unsigned session_;
    /**
     * @brief Child has entered a replacement image since fork.
     */
    bool executed_;
    /**
     * @brief waitpid status after exit.
     */
    unsigned status_;
    /**
     * @brief Per-process descriptor references and flags.
     */
    Descriptor descriptors_[kDescriptorCount];
    /**
     * @brief Dispositions shared by all threads.
     */
    Abi::SignalAction signals_[Abi::kSignalCount];
    /**
     * @brief Process-directed pending signals.
     */
    SignalQueue pending_signals_;
    /**
     * @brief Last uncollected stop or continue status.
     */
    unsigned wait_event_;
    /**
     * @brief Default stop action has suspended the process.
     */
    bool stopped_;
    /**
     * @brief True when all threads and user resources were released.
     */
    bool exited_;
    /**
     * @brief Whether SVC requests use the alternate AArch64 ABI.
     */
    bool compat_abi_;
    /**
     * @brief Current process heap break, zero before the first heap request.
     */
    uintptr_t heap_break_;
    /**
     * @brief Suspended single-threaded parent whose address space is temporarily owned here.
     */
    Process* vfork_parent_;
};

}  // namespace XOS::MiniOS::Detail

#endif
