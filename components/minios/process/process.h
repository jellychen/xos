/**
 * @file process.h
 * @brief Kernel entry points for the EL0 scheduler and user program catalog.
 */

#ifndef MINIOS_PROCESS_PROCESS_H
#define MINIOS_PROCESS_PROCESS_H

namespace XOS::MiniOS::Detail {

/**
 * @brief Configures the EL0 MMU and its scheduler interrupt.
 */
void InitializeProcesses() noexcept;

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
 * @brief Makes threads waiting for a descriptor operation runnable again.
 */
void WakeIo() noexcept;

/**
 * @brief Deasserts an interrupt used by the AArch64 process runtime.
 * @param interrupt Active GIC interrupt ID.
 */
void HandleProcessInterrupt(unsigned interrupt) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
