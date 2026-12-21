/**
 * @file foreground-smp.h
 * @brief Single-owner user frames on foreground SMP targets.
 */

#ifndef MINIOS_ARCH_FOREGROUND_SMP_H
#define MINIOS_ARCH_FOREGROUND_SMP_H

#include "kernel/cache-line.h"

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/*
 * The current foreground boards support up to eight logical CPUs.
 */
constexpr unsigned kForegroundCpus = 8;

/**
 * @brief One independently writable handoff line per secondary CPU.
 * @details The owner publishes the borrowed frame through state_. Stacks,
 * trap areas and descriptor tables must stay outside the scheduler scan.
 */
struct alignas(kCacheLineBytes) ForegroundWorker {
    /**
     * @brief Architecture-specific dispatch state, published with release ordering.
     */
    unsigned state_;

    /**
     * @brief Thread identifier available to local identity queries.
     */
    unsigned id_;

    /**
     * @brief Borrowed register frame retained until the scheduler collects the result.
     */
    uintptr_t* frame_;

    /**
     * @brief Trap or yield cause returned with the saved frame.
     */
    unsigned reason_;

    /**
     * @brief Whether local translations must be refreshed before user entry.
     */
    bool refresh_;
};

static_assert(sizeof(ForegroundWorker) == kCacheLineBytes);

/**
 * @brief Start secondary CPUs after installing the shared translation tables.
 */
void StartForegroundCpus() noexcept;

/**
 * @brief Invalidate each worker's translations on its next slice.
 */
void InvalidateForegroundSlices() noexcept;

/**
 * @return Number of online CPUs including the primary.
 */
[[nodiscard]] unsigned ForegroundCpuCount() noexcept;

/**
 * @brief Lend one runnable thread to an idle hardware CPU.
 * @param cpu Nonzero online CPU index.
 * @param frame User registers owned by the worker until completion.
 * @param id Native thread identifier.
 */
void DispatchForegroundSlice(unsigned cpu, uintptr_t* frame, unsigned id) noexcept;

/**
 * @brief Tests whether a worker has stopped without waiting for its slice.
 * @param cpu CPU with an outstanding slice.
 * @return True when the frame can be collected immediately.
 */
[[nodiscard]] bool ForegroundSliceReady(unsigned cpu) noexcept;

/**
 * @brief Reacquire the frame after the worker stops using it.
 * @param cpu CPU with an outstanding slice.
 * @return Zero for a syscall, one for preemption, two for a fault. On a fault, frame word
 * zero carries the data address or zero for a non-memory exception.
 */
[[nodiscard]] unsigned FinishForegroundSlice(unsigned cpu) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
