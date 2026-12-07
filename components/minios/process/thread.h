/**
 * @file thread.h
 * @brief Scheduler slot that owns the state of an EL0 thread.
 */

#ifndef MINIOS_PROCESS_THREAD_H
#define MINIOS_PROCESS_THREAD_H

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
     * @brief Thread has exited and its result can be collected.
     */
    ZOMBIE,
};

/**
 * @brief A scheduled thread and its reference to the owning address space.
 */
struct Thread {
    /**
     * @brief Saved EL0 registers and exception return state.
     */
    UserContext frame_;
    /**
     * @brief Owning process until the slot is released.
     */
    Process* process_;
    /**
     * @brief Return value for pthread_join.
     */
    uintptr_t result_;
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
