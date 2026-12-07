/**
 * @file file-system.h
 * @brief Path resolution and per-process filesystem descriptors.
 */

#ifndef MINIOS_FS_FILE_SYSTEM_H
#define MINIOS_FS_FILE_SYSTEM_H

#include "abi/syscall.h"
#include "fs/rom.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Initializes root and mounts its optional backing volume.
 */
void InitializeFileSystem() noexcept;

/**
 * @brief Performs a filesystem syscall, including checked user-buffer access.
 * @param process Current process resource owner.
 * @param call Requested syscall.
 * @param args Saved argument registers.
 * @return Signed syscall result.
 */
[[nodiscard]] int64_t
DispatchFile(Process& process, Abi::Syscall call, const uint64_t* args) noexcept;

/**
 * @brief Opens a regular executable through filesystem path resolution.
 * @param origin Starting directory inode for relative paths.
 * @param path NUL-terminated executable path.
 * @param executable Borrowed file view valid through the synchronous ELF load.
 * @return Zero or a negative ABI error.
 */
[[nodiscard]] int FindExecutable(unsigned origin, const char* path, RomFile& executable) noexcept;

/**
 * @brief Opens a checked kernel pathname for spawn file actions.
 * @param process Owning process.
 * @param path Kernel pathname buffer.
 * @param flags POSIX open flags.
 * @param mode Creation permission bits.
 * @return New descriptor or a negative error.
 */
[[nodiscard]] int
OpenForProcess(Process& process, const char* path, unsigned flags, unsigned mode) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
