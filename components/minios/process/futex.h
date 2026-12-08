/**
 * @file futex.h
 * @brief Scheduler interface for process-private word waits.
 */

#ifndef MINIOS_PROCESS_FUTEX_H
#define MINIOS_PROCESS_FUTEX_H

#include "process/thread.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Result reserved for a caller parked on a word wait.
 */
constexpr int kParkOnFutex = -4097;

/**
 * @brief Runs a private-address-space futex wait, wake or requeue operation.
 * @param thread Calling thread.
 * @param threads Scheduler thread slots.
 * @param count Number of slots.
 * @param args Futex arguments.
 * @return Result or kParkOnFutex if the caller has been parked.
 */
[[nodiscard]] int
WaitOnFutex(Thread& thread, Thread* threads, unsigned count, const uint64_t* args) noexcept;

/**
 * @brief Wakes one waiter after the thread exit path clears its TID.
 * @param process Address space containing the word.
 * @param threads Scheduler slots.
 * @param count Number of slots.
 * @param address Cleared user word.
 */
void WakeFutexJoiner(
    const Process& process,
    Thread*        threads,
    unsigned       count,
    uintptr_t      address) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
