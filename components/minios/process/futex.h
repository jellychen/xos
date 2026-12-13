/**
 * @file futex.h
 * @brief Scheduler interface for process-private word waits.
 */

#ifndef MINIOS_PROCESS_FUTEX_H
#define MINIOS_PROCESS_FUTEX_H

#include "process/thread.h"

namespace XOS::MiniOS::Detail {

class AddressSpace;

/**
 * @brief Result reserved for a caller parked on a word wait.
 */
constexpr int kParkOnFutex = -4097;

/**
 * @brief Verifies that the only user access of this futex call needs no page fault.
 */
[[nodiscard]] bool ResidentFutex(const AddressSpace& space, const uint64_t* args) noexcept;

/**
 * @brief Completes a private futex call locally or queues an untimed worker wait.
 */
[[nodiscard]] bool TryWorkerFutex(Thread& thread, uint64_t* args) noexcept;

/**
 * @brief Sizes the private futex wait table in proportion to the thread table.
 * @param capacity Maximum boot-configured thread count.
 */
void InitializeFutexQueues(unsigned capacity) noexcept;

/**
 * @brief Unlinks a pending futex wait before a timeout, interruption or thread teardown.
 * @param thread Thread whose wait is ending, possibly unqueued.
 */
void RemoveFutexWait(Thread& thread) noexcept;

/**
 * @brief Updates the position of a parked waiter after its priority changes.
 * @param thread Thread whose scheduling priority changed, possibly unqueued.
 */
void ReorderFutexWait(Thread& thread) noexcept;

/**
 * @brief Runs a private-address-space futex wait, wake or requeue operation.
 * @param thread Calling thread.
 * @param args Futex arguments.
 * @return Result or kParkOnFutex if the caller has been parked.
 */
[[nodiscard]] int WaitOnFutex(Thread& thread, const uint64_t* args) noexcept;

/**
 * @brief Wakes one waiter after the thread exit path clears its TID.
 * @param process Address space containing the word.
 * @param address Cleared user word.
 */
void WakeFutexJoiner(const Process& process, uintptr_t address) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
