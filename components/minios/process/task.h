/**
 * @file task.h
 * @brief Resources owned by a user process, independent of its threads.
 */

#ifndef MINIOS_PROCESS_TASK_H
#define MINIOS_PROCESS_TASK_H

#include "abi/signal.h"
#include "arch/arm64/mmu.h"
#include "process/signal-queue.h"
#include "process/descriptor-table.h"
#include "process/resource-limits.h"
#include "process/wait-queue.h"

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
     * @brief Live parent, or null after adoption by the kernel.
     */
    Process* parent_;
    /**
     * @brief First child and neighbors in the parent's list, including unreaped exits.
     */
    Process* first_child_;
    Process* previous_sibling_;
    Process* next_sibling_;
    /**
     * @brief Published threads and contexts waiting for any child in a requested group.
     */
    Thread*   threads_;
    /** @brief Leases borrowing this process's mappings, owned by the boot scheduler. */
    Thread* workers_;
    WaitQueue child_waiters_;
    /**
     * @brief Parent threads waiting for this specific process to change state.
     */
    WaitQueue status_waiters_;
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
    DescriptorTable descriptors_;
    /**
     * @brief Resource ceilings and pending file-size signal for this syscall.
     */
    ResourceLimits limits_;
    bool file_limit_signal_;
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

    /**
     * @brief Reads the current parent ID, including kernel adoption.
     * @return Live parent ID or zero.
     */
    [[nodiscard]] unsigned ParentId() const noexcept {
        return parent_ == nullptr ? 0 : parent_->id_;
    }
};

}  // namespace XOS::MiniOS::Detail

#endif
