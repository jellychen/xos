/**
 * @file thread.h
 * @brief Scheduler slot that owns the state of an EL0 thread.
 */

#ifndef MINIOS_PROCESS_THREAD_H
#define MINIOS_PROCESS_THREAD_H

#include "abi/signal-stack.h"
#include "arch/arm64/fpsimd.h"
#include "process/signal-queue.h"
#include "process/wait-queue.h"
#include "arch/arm64/user-context.h"

namespace XOS::MiniOS::Detail {

struct Process;

/**
 * @brief Scheduling and collection state of an EL0 thread slot.
 */
enum class ThreadState {
    /**
     * @brief Slot is available for another thread.
     */
    FREE,

    /**
     * @brief Context can execute or is currently executing.
     */
    RUNNABLE,

    /**
     * @brief Thread is blocked in waitpid.
     */
    CHILD,

    /**
     * @brief Thread is blocked in pthread_join.
     */
    JOIN,

    /**
     * @brief Thread is waiting for descriptor I/O readiness.
     */
    IO,

    /**
     * @brief Thread is sleeping without a descriptor dependency.
     */
    SLEEP,

    /**
     * @brief Thread blocked in sigsuspend with a temporary signal mask.
     */
    SIGNAL,

    /**
     * @brief Waiting to synchronously consume one of a requested set of signals.
     */
    SIGNAL_WAIT,

    /**
     * @brief Thread is waiting for a futex wake or timeout.
     */
    FUTEX,

    /**
     * @brief Parent of a vfork child waiting for that child to exec or exit.
     */
    VFORK,

    /**
     * @brief Thread has exited and its result can be collected.
     */
    ZOMBIE,
};

/**
 * @brief Source of a possible short handoff between ordinary threads.
 */
enum class Handoff : unsigned char {
    NONE,
    PIPE,
    FUTEX,
    START,
};

/**
 * @brief A scheduled thread and its reference to the owning address space.
 */
struct Thread {
    /**
     * @brief Stable task-table index retained across reuse of this slot.
     */
    unsigned slot_index_;

    /**
     * @brief Clears a recycled context without changing its scheduler index.
     */
    void ResetSlot() noexcept {
        const unsigned index = slot_index_;
        *this                = {};
        slot_index_          = index;
    }

    /**
     * @brief Queue links for the boot CPU's runnable list at this priority.
     */
    Thread* ready_previous_;

    /**
     * @brief Successor in ready order.
     */
    Thread* ready_next_;

    /**
     * @brief AVL links used only while the ordinary queue has an active index.
     */
    Thread* ready_parent_;

    /**
     * @brief Left and right children in the runtime index.
     */
    Thread* ready_child_[2];

    /**
     * @brief Cached tree height for scheduling index rebalancing.
     */
    unsigned ready_height_;

    /**
     * @brief Static round-robin priority, or zero for ordinary scheduling.
     */
    unsigned priority_;

    /**
     * @brief Accounted CPU time on the shared ordinary scheduling clock, in counter ticks.
     */
    uint64_t virtual_runtime_;

    /**
     * @brief Next context held by a secondary CPU in the boot CPU's lease list.
     */
    Thread* next_lease_;

    /**
     * @brief Slot referencing this thread in the lease list.
     */
    Thread** lease_link_;

    /**
     * @brief Process-local worker list for address space quiescence.
     */
    Thread* next_worker_;

    /**
     * @brief Slot referencing this thread in its process worker list.
     */
    Thread** worker_link_;

    /**
     * @brief Logical worker CPU currently holding this context, or zero.
     */
    unsigned leased_cpu_;

    /**
     * @brief CPU 0 granted the sole thread exclusive use of the page tables for this lease.
     */
    bool exclusive_space_;

    /**
     * @brief Most recent private page installed within the current worker lease, or zero.
     */
    uintptr_t lease_page_;

    /**
     * @brief Next thread in the worker-private run queue.
     */
    Thread* next_slice_;

    /**
     * @brief Counter ticks consumed during this execution slice.
     */
    uint64_t slice_ticks_;

    /**
     * @brief Uninterrupted real-time execution since the last blocking call.
     */
    uint64_t realtime_ticks_;

    /**
     * @brief Real-time tick threshold for the next warning.
     */
    uint64_t next_rt_warning_;

    /**
     * @brief True for a synchronous exception published by a secondary CPU.
     */
    bool remote_trap_;

    /**
     * @brief Completed an ordinary yield with only global peers available.
     */
    bool yielded_;

    /**
     * @brief Short local handoff for a new sibling, pipe delivery or futex wake.
     */
    Handoff local_handoff_;

    /**
     * @brief ESR_EL1 captured by the secondary CPU at the user exception.
     */
    uint64_t remote_syndrome_;

    /**
     * @brief FAR_EL1 captured on the secondary CPU before migrating to CPU 0.
     */
    uintptr_t remote_fault_;

    /**
     * @brief Saved EL0 registers and exception return state.
     */
    UserContext frame_;

    /**
     * @brief Floating-point and vector state saved when another thread owns the registers.
     */
    FpsimdContext fpsimd_;

    /**
     * @brief Owning process until the slot is released.
     */
    Process* process_;

    /**
     * @brief Neighboring published contexts in the owning process, including joinable exits.
     */
    Thread* process_previous_;

    /**
     * @brief Next thread sharing this process.
     */
    Thread* process_next_;

    /**
     * @brief Native threads waiting for this context's exit or detachment.
     */
    WaitQueue join_waiters_;

    /**
     * @brief Return value for pthread_join.
     */
    uintptr_t result_;

    /**
     * @brief True when native thread exit should release the slot without a joiner.
     */
    bool detached_;

    /**
     * @brief Whether cancellation requests must remain pending until cancellation is enabled.
     */
    bool cancel_disabled_;

    /**
     * @brief Whether cancellation may interrupt ordinary execution.
     */
    bool cancel_async_;

    /**
     * @brief The active socket call owns the current absolute deadline.
     */
    bool timed_socket_;

    /**
     * @brief User entry address invoked to handle cancellation.
     */
    uintptr_t cancel_pc_;

    /**
     * @brief Absolute counter deadline retained while retrying a timed syscall, or zero.
     */
    uint64_t deadline_;

    /**
     * @brief One-based index of the current wait in the deadline heap, or zero when unqueued.
     */
    unsigned deadline_index_;

    /**
     * @brief Latency histogram channel retained across retries of the same I/O call.
     */
    unsigned io_channel_;

    /**
     * @brief Counter timestamp retained across retries of a blocked operation.
     */
    uint64_t io_begin_;

    /**
     * @brief Stream prefix already copied before a blocking MSG_WAITALL retry.
     */
    size_t received_;

    /**
     * @brief Owning resource wait queue and neighboring waits while this context is parked.
     */
    WaitQueue* wait_queue_;

    /**
     * @brief Previous thread blocked on the same wait queue.
     */
    Thread* wait_previous_;

    /**
     * @brief Next thread blocked on the same wait queue.
     */
    Thread* wait_next_;

    /**
     * @brief Optional resource selector, such as the slot for a direct descriptor wait.
     */
    uint64_t wait_key_;

    /**
     * @brief User address cleared and woken when the thread exits.
     */
    uintptr_t clear_tid_;

    /**
     * @brief Thread's blocked signal set.
     */
    uint64_t signal_mask_;

    /**
     * @brief Thread-directed pending signals.
     */
    SignalQueue pending_signals_;

    /**
     * @brief Optional alternate signal stack.
     */
    Abi::SignalStack signal_stack_;

    /**
     * @brief Active frame stack addresses, outermost first.
     */
    uintptr_t signal_frames_[8];

    /**
     * @brief Count of pending user signal returns.
     */
    unsigned signal_depth_;

    /**
     * @brief Restart point for the last blocking SVC.
     */
    ThreadState parked_call_;

    /**
     * @brief Completed submissions retained while an io_uring_enter wait is retried.
     */
    unsigned ring_submitted_;

    /**
     * @brief Original signal mask during sigsuspend.
     */
    uint64_t suspend_mask_;

    /**
     * @brief True while sigsuspend owns the temporary mask.
     */
    bool suspended_for_signal_;

    /**
     * @brief Signals retained for a parked synchronous wait rather than for a handler.
     */
    uint64_t wait_signals_;

    /**
     * @brief Native stack to unmap when the thread is collected.
     */
    uintptr_t managed_stack_;

    /**
     * @brief Aligned private address or tagged shared frame offset while parked.
     */
    uintptr_t futex_;

    /**
     * @brief Wake bitset for that futex wait, zero when not linked in a wait queue.
     */
    uint32_t futex_mask_;

    /**
     * @brief Queue priority captured under the bucket lock.
     */
    unsigned char futex_priority_;

    /**
     * @brief Worker has queued a wait but still owns the saved register frame.
     */
    bool worker_wait_;

    /**
     * @brief Neighboring waiters in the futex bucket's FIFO list.
     */
    Thread* futex_previous_;

    /**
     * @brief Next waiter in the futex bucket.
     */
    Thread* futex_next_;

    /**
     * @brief User-visible thread ID.
     */
    unsigned id_;

    /**
     * @brief Current scheduling state.
     */
    ThreadState state_;
};

}  // namespace XOS::MiniOS::Detail

#endif
