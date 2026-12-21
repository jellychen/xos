/**
 * @file virt-topology.h
 * @brief CPU, RAM and interrupt-controller discovery on AArch64 Arm virt.
 */

#ifndef MINIOS_ARCH_ARM64_VIRT_TOPOLOGY_H
#define MINIOS_ARCH_ARM64_VIRT_TOPOLOGY_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Loads the machine's firmware configuration before enabling address translation.
 * @return True when the machine supplied a readable FDT and RAM range.
 */
[[nodiscard]] bool ReadVirtTopology() noexcept;

/**
 * @brief Visits each enabled CPU described by firmware in device-tree order.
 * @param visit Callback receiving the complete MPIDR affinity.
 */
void VisitVirtCpus(void (*visit)(uint64_t affinity) noexcept) noexcept;

/**
 * @brief Reads the current processor's hardware affinity.
 * @return Architected MPIDR affinity fields without status bits.
 */
[[nodiscard]] uint64_t HardwareCpuAffinity() noexcept;

/**
 * @brief Returns the exclusive end of the boot RAM bank.
 * @return Physical address of the first byte beyond RAM.
 */
[[nodiscard]] uintptr_t VirtRamEnd() noexcept;

/**
 * @brief Visits the contiguous and sparse RAM ranges supplied by firmware.
 * @param visit Callback receiving the start and exclusive end of each enabled bank.
 */
void VisitVirtRam(void (*visit)(uintptr_t, uintptr_t) noexcept) noexcept;

/**
 * @brief Returns the first reserved address after the allocator's proposed start.
 * @param first Lowest physical address to consider.
 * @param limit Exclusive ceiling imposed by the translation layout.
 * @return Exclusive upper limit for general-purpose physical pages.
 */
[[nodiscard]] uintptr_t VirtAllocationEnd(uintptr_t first, uintptr_t limit) noexcept;

/**
 * @brief Selects the PSCI CPU_ON calling convention described by firmware.
 * @return True if either HVC or SMC PSCI is available.
 */
[[nodiscard]] bool HasVirtPsci() noexcept;

/**
 * @brief Requests a system-wide reset or shutdown. Returns only on firmware failure.
 */
void RequestSystemPower(bool restart) noexcept;

/**
 * @brief Executes the firmware's PSCI CPU_ON request for a discovered CPU.
 * @param affinity Full MPIDR address of the target.
 * @param entry Physical entry point.
 * @param context Boot record address passed in x0.
 * @return PSCI status with zero indicating successful submission.
 */
[[nodiscard]] int StartVirtCpu(uint64_t affinity, uintptr_t entry, uintptr_t context) noexcept;

/**
 * @brief Returns whether the firmware uses the GICv3 interface.
 * @return True when the configured controller is GICv3.
 */
[[nodiscard]] bool HasVirtGicV3() noexcept;

/**
 * @brief Returns the GICv3 distributor MMIO address.
 * @return Physical base from the controller's first reg tuple.
 */
[[nodiscard]] uintptr_t VirtGicDistributor() noexcept;

/**
 * @brief Visits the firmware-described GICv3 redistributor MMIO regions.
 * @param visit Callback receiving the physical region base and byte count.
 */
void VisitVirtRedistributors(void (*visit)(uintptr_t base, size_t size) noexcept) noexcept;

/**
 * @brief Returns the spacing between GICv3 redistributor frames, if specified.
 * @return Firmware stride in bytes, or zero for the architectural default.
 */
[[nodiscard]] size_t VirtRedistributorStride() noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
