/**
 * @file socket.h
 * @brief Descriptor and user-memory access for foreground local socket calls.
 */

#ifndef MINIOS_PROCESS_FOREGROUND_SOCKET_H
#define MINIOS_PROCESS_FOREGROUND_SOCKET_H

#include "process/foreground/caller.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Finds or creates a socket path relative to the active working directory.
 * @param process Active caller.
 * @param path Terminated path from the address snapshot.
 * @param bind Create and pin an exclusive entry rather than looking one up.
 * @return Stable RAM inode or negative error.
 */
[[nodiscard]] int LocalSocketNode(const Process& process, const char* path, bool bind) noexcept;

/**
 * @brief Causes blocked transfers and multiplexed waits to rescan socket state.
 */
void WakeSocketWaiters() noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
