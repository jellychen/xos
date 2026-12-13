/**
 * @file file-lock.h
 * @brief Process-owned advisory byte ranges on open files.
 */

#ifndef MINIOS_PROCESS_FILE_LOCK_H
#define MINIOS_PROCESS_FILE_LOCK_H

#include "process/descriptor.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Queries conflicts or changes a nonblocking advisory lock.
 * @param owner Caller whose limit and user buffers apply.
 * @param file Open description resolved before entering the lock manager.
 * @param address User address of a flock record.
 * @param query True to report the first conflict without changing any locks.
 * @return Zero on success or a negative error with existing locks intact.
 */
int ControlFileLock(Process& owner, OpenDescription& file, uintptr_t address, bool query) noexcept;

/**
 * @brief Drops process locks when any descriptor for the inode closes.
 * @param owner Process giving up its locks.
 * @param file Borrowed file description about to be detached.
 */
void DropFileLocks(Process& owner, const OpenDescription& file) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif  // MINIOS_PROCESS_FILE_LOCK_H
