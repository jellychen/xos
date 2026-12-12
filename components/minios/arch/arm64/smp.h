/**
 * @file smp.h
 * @brief Arm virt secondary CPU startup and EL0 dispatch mailboxes.
 */

#ifndef MINIOS_ARCH_ARM64_SMP_H
#define MINIOS_ARCH_ARM64_SMP_H

#include "arch/arm64/user-context.h"
#include "arch/arm64/fpsimd.h"
#include "arch/arm64/user-query.h"

namespace XOS::MiniOS::Detail {

class AddressSpace;
struct Thread;

/**
 * @brief Returns the first byte after the CPU records and fixed boot layout.
 * @return Beginning of potential general-purpose RAM.
 */
[[nodiscard]] uintptr_t CpuStorageEnd() noexcept;

constexpr unsigned kVirtualTimerIrq = 27;
constexpr unsigned kWorkerInterrupt = 1;

/**
 * @brief Exclusive handoff of an EL0 slice and its resulting exception to the boot CPU.
 */
struct CpuWork {
    /** @brief Opaque to workers, used only by the boot scheduler. */
    Thread* owner_;
    /**
     * @brief Borrowed address space, immutable and live until completion.
     */
    const AddressSpace* space_;
    /**
     * @brief Stable ID and ABI information for syscalls completed on this worker.
     */
    UserQueryIdentity identity_;
    /**
     * @brief User integers, PC, stack and thread pointer.
     */
    UserContext frame_;
    /**
     * @brief Entire user floating-point and vector state.
     */
    FpsimdContext fpsimd_;
    /**
     * @brief ESR_EL1 captured on a worker synchronous exception.
     */
    uint64_t syndrome_;
    /**
     * @brief FAR_EL1 captured at the original exception.
     */
    uintptr_t fault_;
    /**
     * @brief Worker-local start tick while executing, elapsed ticks once published.
     */
    uint64_t run_ticks_;
    /**
     * @brief True for a synchronous exception to dispatch on the boot CPU.
     */
    bool synchronous_;
    /**
     * @brief True if a worker completed its virtual timer slice.
     */
    bool expired_;
};

/**
 * @brief Powers on every discovered secondary CPU through PSCI.
 */
void StartSecondaryCpus() noexcept;

/**
 * @brief Builds CPU records and stacks in unused firmware-described RAM.
 * @return True when all discovered CPUs have backing storage.
 */
[[nodiscard]] bool InitializeCpuTopology() noexcept;

/**
 * @brief Returns the number of CPUs discovered at boot.
 * @return Upper bound on logical CPU indices, including CPUs still starting.
 */
[[nodiscard]] unsigned CpuCount() noexcept;

/** @brief Returns the number of CPUs available for dispatch, including the boot CPU. */
[[nodiscard]] unsigned OnlineCpuCount() noexcept;

/** @brief Returns the logical CPU for an MPIDR affinity or CpuCount() if absent. */
[[nodiscard]] unsigned CpuForAffinity(uint64_t affinity) noexcept;

/**
 * @brief Returns this CPU's dense scheduler identifier.
 * @return Index with the boot CPU always at zero.
 */
[[nodiscard]] unsigned CpuIndex() noexcept;

/**
 * @brief Reports whether a CPU has installed page tables, vectors and interrupt routing.
 * @param cpu Candidate CPU index.
 * @return True once it can receive work.
 */
[[nodiscard]] bool IsCpuOnline(unsigned cpu) noexcept;

/**
 * @brief Returns the next worker that can receive a slice.
 * @return An idle worker in cyclic order, or zero when all are busy or offline.
 */
[[nodiscard]] unsigned FindIdleCpu() noexcept;

/** @brief Reports secondary CPU slice and local syscall totals. */
void PrintWorkerStatistics() noexcept;

/**
 * @brief Looks up the affinity used by the platform interrupt controller.
 * @param cpu Logical CPU index.
 * @return Affinity formatted as MPIDR.
 */
[[nodiscard]] uint64_t CpuAffinity(unsigned cpu) noexcept;

/**
 * @brief Records the interrupt interface associated with a logical CPU.
 * @param cpu Logical CPU index.
 * @param target GICv2 target mask or GICv3 redistributor address.
 */
void SetCpuInterruptTarget(unsigned cpu, uintptr_t target) noexcept;

/**
 * @brief Finds the interrupt interface associated with a logical CPU.
 * @param cpu Logical CPU index.
 * @return GICv2 target mask or GICv3 redistributor address.
 */
[[nodiscard]] uintptr_t CpuInterruptTarget(unsigned cpu) noexcept;

/**
 * @brief Requests the active lease back, ignoring late or duplicate requests.
 * @param cpu Logical destination CPU.
 */
void RecallCpuWork(unsigned cpu) noexcept;

/**
 * @brief Publishes one EL0 slice to an available secondary CPU.
 * @param cpu Online secondary CPU with no outstanding work.
 * @param owner Scheduler context retained until collection.
 * @param space User page tables retained by the boot scheduler until collection.
 * @param frame Initial user registers.
 * @param fpsimd Initial user FP/SIMD registers.
 * @param identity Stable ID and ABI information for local queries.
 */
void QueueCpuWork(
    unsigned                 cpu,
    Thread&                  owner,
    const AddressSpace&      space,
    const UserContext&       frame,
    const FpsimdContext&     fpsimd,
    const UserQueryIdentity& identity) noexcept;

/**
 * @brief Removes one CPU from the boot scheduler's completion queue.
 * @return A worker awaiting collection, or zero if the queue is empty.
 */
[[nodiscard]] unsigned TakeCompletedCpu() noexcept;

/**
 * @brief Acquires a completed slice, including ordered register and user-memory writes.
 * @param cpu Worker with an outstanding slice.
 * @return Borrowed result or null until completion. Valid until the next work is queued.
 */
[[nodiscard]] const CpuWork* CompletedCpuWork(unsigned cpu) noexcept;

/**
 * @brief Makes a completed worker available once the scheduler copied its result.
 * @param cpu Secondary CPU whose slice was collected.
 */
void ReleaseCpuWork(unsigned cpu) noexcept;

/**
 * @brief Handles a local worker syscall or IRQ, or records the outcome of a slice.
 * @param frame Saved EL0 register state.
 * @param irq True for an interrupt.
 * @return True when the worker should leave user mode and publish the saved result.
 */
[[nodiscard]] bool RecordWorkerTrap(UserContext& frame, bool irq) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
