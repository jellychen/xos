/**
 * @file smp.h
 * @brief Arm virt secondary CPU startup and EL0 dispatch mailboxes.
 */

#ifndef MINIOS_ARCH_ARM64_SMP_H
#define MINIOS_ARCH_ARM64_SMP_H

#include "arch/arm64/user-context.h"

namespace XOS::MiniOS::Detail {

class AddressSpace;

/**
 * @brief Returns the CPU's single returned frame slot. Access only via atomic operations.
 * @param cpu Index of a discovered CPU.
 * @return Storage in the boot-allocated CPU record.
 */
[[nodiscard]] uintptr_t& CpuFrameSlot(unsigned cpu) noexcept;
struct Thread;

/**
 * @brief Returns the first byte after the CPU records and fixed boot layout.
 * @return Beginning of potential general-purpose RAM.
 */
[[nodiscard]] uintptr_t CpuStorageEnd() noexcept;

constexpr unsigned kVirtualTimerIrq = 27;
constexpr unsigned kWorkerInterrupt = 1;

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

/**
 * @brief Returns the number of CPUs available for dispatch, including the boot CPU.
 */
[[nodiscard]] unsigned OnlineCpuCount() noexcept;

/**
 * @brief Returns the logical CPU for an MPIDR affinity or CpuCount() if absent.
 */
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

/**
 * @brief Reports secondary CPU slice and local syscall totals.
 */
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
 * @brief Selects a currently idle CPU or an unpublished ordinary queue with spare time.
 * @param priority Zero for ordinary work, nonzero for dedicated real-time slices.
 * @return Logical CPU or zero to leave the candidate in the global queue.
 */
[[nodiscard]] unsigned SelectWorker(unsigned priority) noexcept;

/**
 * @brief Stages an exclusively leased thread without waking a CPU mid-batch.
 * @param cpu Logical CPU returned by SelectWorker.
 * @param thread Borrowed context with stable mappings and saved FP registers.
 */
void QueueCpuWork(unsigned cpu, Thread& thread) noexcept;

/**
 * @brief Publishes all staged run queues with one dispatch interrupt per CPU.
 * @param backlog True if runnable work remains on the scheduler CPU.
 * @param sleeping True when CPU 0 has no local work and can take part of a busy queue.
 */
void DispatchWorkers(bool backlog, bool sleeping = false) noexcept;

/**
 * @brief Closes the idle-worker offers and reconciles all direct migrations on CPU 0.
 * @details Called before draining completions or using a lease's CPU as an IRQ target.
 */
void FinishWorkerMigration() noexcept;

/**
 * @brief Removes one CPU from the boot scheduler's completion queue.
 * @return A worker awaiting collection, or zero if the queue is empty.
 */
[[nodiscard]] unsigned TakeCompletedCpu() noexcept;

/**
 * @brief Checks whether a CPU has returned all of its borrowed contexts.
 * @param cpu Secondary CPU with outstanding work.
 * @return True after switching back to kernel mappings.
 */
[[nodiscard]] bool CompletedCpuWork(unsigned cpu) noexcept;

/**
 * @brief Drains a completed worker after TakeCompletedCpu acquired its writes.
 * @param cpu Logical CPU from the completion list.
 * @return A thread with updated user registers or null at the end of the queue.
 */
[[nodiscard]] Thread* PopCpuWork(unsigned cpu) noexcept;

/**
 * @brief Returns a drained worker to the idle scheduler FIFO.
 * @param cpu Logical index of a completed worker.
 * @return Number of virtual timer expirations observed in this batch.
 */
[[nodiscard]] unsigned ReleaseCpuWork(unsigned cpu) noexcept;

/**
 * @brief Handles a local worker syscall or IRQ, or records the outcome of a slice.
 * @param frame Saved EL0 register state.
 * @param irq True for an interrupt.
 * @return Next register frame or null to leave user execution.
 */
[[nodiscard]] const UserContext* RecordWorkerTrap(UserContext& frame, bool irq) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
