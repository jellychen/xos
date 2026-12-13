/**
 * @file signal.h
 * @brief Pending signal management and POSIX behavior at scheduler return.
 */

#ifndef MINIOS_PROCESS_SIGNAL_H
#define MINIOS_PROCESS_SIGNAL_H

#include "process/signal-info.h"
#include "process/task.h"
#include "process/thread.h"

namespace XOS::MiniOS::Detail {

/*
 * Internal scheduler result used when sigtimedwait needs a matching signal.
 */
constexpr int kWaitForSignal = -4093;

/**
 * @brief Returns the bit associated with a validated nonzero signal number.
 * @param number Signal in the range 1 to 64.
 * @return Signal mask bit.
 */
[[nodiscard]] constexpr uint64_t SignalBit(unsigned number) noexcept {
    return uint64_t{1} << (number - 1);
}

/**
 * @brief Tests whether a stop or continue disposition is in effect.
 * @param number Signal number.
 * @return True for one of the four default job-control stop signals.
 */
[[nodiscard]] bool IsStopSignal(unsigned number) noexcept;

/**
 * @brief Determines whether the current disposition discards a standard signal.
 * @param process Process owning the disposition.
 * @param number Signal number.
 * @return True for an explicit ignore or ignored default action.
 */
[[nodiscard]] bool IgnoresSignal(const Process& process, unsigned number) noexcept;

/**
 * @brief Coalesces a standard signal or appends a real-time occurrence.
 * @param queue Process or thread pending queue.
 * @param info Validated signal and origin metadata.
 * @return False only when the real-time queue is full.
 */
bool QueueSignal(SignalQueue& queue, SignalInfo info) noexcept;

/**
 * @brief Removes all occurrences selected by a mask from one pending queue.
 * @param queue Pending queue to update.
 * @param mask Set of signals to discard.
 */
void DiscardSignals(SignalQueue& queue, uint64_t mask) noexcept;

/**
 * @brief Returns the combined pending set before applying asynchronous or synchronous masks.
 * @param thread Thread whose process and thread queues are inspected.
 * @return Union of the pending masks.
 */
[[nodiscard]] uint64_t PendingSignals(const Thread& thread) noexcept;

/**
 * @brief Consumes a requested signal or prepares to block until one arrives.
 * @param thread Caller and deadline owner.
 * @param args User signal set, optional info, optional duration and signal set width.
 * @return Signal number, a negative error, or the signal wait marker.
 */
[[nodiscard]] int WaitForQueuedSignal(Thread& thread, const uint64_t* args) noexcept;

/**
 * @brief Finds signals eligible for delivery to a thread.
 * @param thread Scheduler slot with an initialized process owner.
 * @return Bitset of unblocked process-directed or thread-directed signals.
 */
[[nodiscard]] uint64_t DeliverableSignals(const Thread& thread) noexcept;

/**
 * @brief Selects an eligible signal and removes its pending bit.
 * @param thread Thread that will receive the signal.
 * @return The selected signal, or an empty record.
 */
[[nodiscard]] SignalInfo TakeSignal(Thread& thread) noexcept;

/**
 * @brief Queries or installs a shared signal disposition.
 * @param process Calling process.
 * @param args Signal number, optional action input/output and signal set size.
 * @return Zero or a negative ABI error.
 */
[[nodiscard]] int ChangeSignalAction(Process& process, const uint64_t* args) noexcept;

/**
 * @brief Reads and optionally updates the calling thread's blocked signal set.
 * @param thread Caller and owner of the mask.
 * @param args Operation, optional input/output and ABI signal set width.
 * @return Zero or a negative ABI error.
 */
[[nodiscard]] int ChangeSignalMask(Thread& thread, const uint64_t* args) noexcept;

/**
 * @brief Completes a mask change on the leasing CPU when no signal or fault needs CPU 0.
 */
[[nodiscard]] bool TryWorkerSignalMask(Thread& thread, uint64_t* args) noexcept;

/**
 * @brief Writes the subset of blocked signals that are pending for the caller.
 * @param thread Caller and owner of the output address.
 * @param output User address of the signal set.
 * @param bytes User signal set size.
 * @return Zero or a negative ABI error.
 */
[[nodiscard]] int ReadPendingSignals(Thread& thread, uintptr_t output, uint64_t bytes) noexcept;

/**
 * @brief Reads or changes a thread's alternate signal stack.
 * @param thread Caller with the user stack configuration.
 * @param input Optional new stack record.
 * @param output Optional old stack record.
 * @return Zero or a negative ABI error.
 */
[[nodiscard]] int ChangeSignalStack(Thread& thread, uintptr_t input, uintptr_t output) noexcept;

/**
 * @brief Parks a thread with a temporary mask until a handler runs.
 * @param thread Calling thread and saved user context.
 * @param input User address of the temporary signal set.
 * @param bytes Signal set size.
 * @return Zero if parked, or a negative error before changing the mask.
 */
[[nodiscard]] int SuspendForSignal(Thread& thread, uintptr_t input, uint64_t bytes) noexcept;

/**
 * @brief Installs a temporary wait mask once for a restartable wait syscall.
 * @param thread Calling thread.
 * @param input Optional user signal set.
 * @param bytes Width of the signal set when input is nonzero.
 * @return Zero or a negative ABI error.
 */
[[nodiscard]] int SetTemporarySignalMask(Thread& thread, uintptr_t input, uint64_t bytes) noexcept;

/**
 * @brief Restores the pre-wait mask on a normal syscall return.
 * @param thread Calling thread.
 */
void RestoreTemporarySignalMask(Thread& thread) noexcept;

/**
 * @brief Prepares the interrupted syscall context for a caught signal.
 * @param thread Thread selected at an exception-return boundary.
 * @param action Handler flags controlling syscall restart.
 * @return Signal mask to restore after returning from the handler.
 */
[[nodiscard]] uint64_t InterruptForSignal(Thread& thread, const Abi::SignalAction& action) noexcept;

/**
 * @brief Resets caught dispositions and thread-local handler resources after a successful exec.
 * @param thread Thread retaining its signal mask and pending signals.
 */
void ResetSignalHandlersOnExec(Thread& thread) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
