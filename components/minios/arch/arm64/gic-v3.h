/**
 * @file gic-v3.h
 * @brief GICv3 interrupts and affinity routing on AArch64 Arm virt.
 */

#ifndef MINIOS_ARCH_ARM64_GIC_V3_H
#define MINIOS_ARCH_ARM64_GIC_V3_H

namespace XOS::MiniOS::Detail {

/**
 * @brief Configures the distributor and discovers each CPU's redistributor before the MMU.
 * @return True if the boot CPU has a usable interrupt interface.
 */
[[nodiscard]] bool InitializeGicV3() noexcept;

/**
 * @brief Wakes the current CPU's redistributor and enables its system-register interface.
 * @return True if the redistributor is present and woke successfully.
 */
[[nodiscard]] bool InitializeGicV3Cpu() noexcept;

/**
 * @brief Enables a local interrupt or routes a peripheral interrupt to the boot CPU.
 * @param interrupt GIC interrupt ID.
 */
void EnableGicV3Interrupt(unsigned interrupt) noexcept;

/**
 * @brief Sends an interprocessor interrupt to a CPU by its full MPIDR affinity.
 * @param interrupt Software-generated interrupt ID.
 * @param cpu Dense logical index of the target CPU.
 */
void SendGicV3Sgi(unsigned interrupt, unsigned cpu) noexcept;

/**
 * @brief Acknowledges the highest-priority Group 1 interrupt.
 * @return GIC interrupt ID.
 */
[[nodiscard]] unsigned BeginGicV3Interrupt() noexcept;

/**
 * @brief Drops the current Group 1 interrupt's priority and deactivates it.
 * @param token ID returned by the acknowledge operation.
 */
void EndGicV3Interrupt(unsigned token) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
