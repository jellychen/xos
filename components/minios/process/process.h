/**
 * @file process.h
 * @brief Kernel entry points for the EL0 scheduler and user program catalog.
 */

#ifndef MINIOS_PROCESS_PROCESS_H
#define MINIOS_PROCESS_PROCESS_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

class AddressSpace;
struct Process;

/**
 * @brief Updates automatic reclaim eligibility when the last thread parks or the first wakes.
 */
void UpdateProcessIdle(Process& process, bool idle) noexcept;

/**
 * @brief On CPU 0, reclaim one cold frame outside the requesting address space.
 */
[[nodiscard]] uintptr_t ReclaimOtherFrame(const AddressSpace& requester) noexcept;

/**
 * @brief Configures the EL0 MMU and its scheduler interrupt.
 */
void InitializeProcesses() noexcept;

/**
 * @brief Stops affected workers and invalidates shared aliases beyond the new EOF.
 */
void RevokeFilePages(unsigned inode, unsigned length) noexcept;

/**
 * @brief Launches the named program and runs its process tree until completion.
 * @param path Name of one registered user program.
 * @param argument Optional NUL-terminated argument copied into the user stack.
 */
void RunPosixProgram(const char* path, const char* argument = nullptr) noexcept;

/**
 * @brief Tests if a running process uses an inode as its working directory.
 * @param inode Directory inode in the mounted namespace.
 * @return True if the directory is held by a live process.
 */
[[nodiscard]] bool IsWorkingDirectory(unsigned inode) noexcept;

/**
 * @brief Deasserts an interrupt used by the AArch64 process runtime.
 * @param interrupt Active GIC interrupt ID.
 */
void HandleProcessInterrupt(unsigned interrupt) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
