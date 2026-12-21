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
     * @brief Global ID of namespace init, or zero in the boot namespace.
     */
    unsigned namespace_id_;

    /**
     * @brief Ephemeral root inode shared by descendants, or the boot root.
     */
    unsigned mount_root_;

#if MINIOS_MODULE_named_semaphore
    /**
     * @brief Named semaphore mappings held by this address space.
     */
    struct SemaphoreMapping* semaphores_;
#endif

    /**
     * @brief Converts global process and group IDs to this namespace's numbering.
     */
    [[nodiscard]] unsigned LocalId(unsigned global) const noexcept {
        return namespace_id_ ? (global < namespace_id_ ? 0 : global - namespace_id_ + 1) : global;
    }

    /**
     * @brief Only namespace roots are visible to the outer supervisor.
     */
    [[nodiscard]] bool CanSee(const Process& target) const noexcept {
        return namespace_id_ == target.namespace_id_ ||
               (!namespace_id_ && target.id_ == target.namespace_id_);
    }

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

    /**
     * @brief Previous child of the same parent.
     */
    Process* previous_sibling_;

    /**
     * @brief Next child of the same parent.
     */
    Process* next_sibling_;

    /**
     * @brief Published threads and contexts waiting for any child in a requested group.
     */
    Thread* threads_;

    /**
     * @brief Leases borrowing this process's mappings, owned by the boot scheduler.
     */
    Thread* workers_;

    /**
     * @brief Circular queue of possible cold-page donors, owned by CPU 0.
     */
    Process* next_donor_;

    /**
     * @brief Predecessor in the list of work donors.
     */
    Process* previous_donor_;

    /**
     * @brief RUNNABLE includes leased threads. Idle is recorded on the last park.
     */
    unsigned runnable_threads_;

    /**
     * @brief Counter timestamp when the last runnable thread left.
     */
    uint64_t idle_since_;

    /**
     * @brief Deferred I/O retaining this address space until exit or exec.
     */
    struct RingRequest* ring_requests_;

    /**
     * @brief Registered memory owned by this address space across inherited rings.
     */
    class RingBuffers* ring_buffers_;

    /**
     * @brief Threads awaiting a change in child status.
     */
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

    /**
     * @brief Normal scheduling adjustment inherited by children in the range -20 to 19.
     */
    int nice_ = 0;

    /**
     * @brief Number of inode locks owned by this process, independent of descriptor aliases.
     */
    unsigned file_locks_ = 0;

    /**
     * @brief Outstanding page pins across all registered I/O rings.
     */
    size_t pinned_pages_ = 0;

    /**
     * @brief Aggregate counter ticks charged at CPU and worker slice boundaries.
     */
    uint64_t cpu_ticks_;

    /**
     * @brief Accumulated CPU tick threshold for the next warning.
     */
    uint64_t next_cpu_warning_;

    /**
     * @brief Whether a file size limit violation requires signal delivery.
     */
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
        return parent_ == nullptr ? 0 : LocalId(parent_->id_);
    }
};

}  // namespace XOS::MiniOS::Detail

#endif
