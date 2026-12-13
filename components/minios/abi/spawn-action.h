/**
 * @file spawn-action.h
 * @brief One bounded POSIX spawn file action shared by C applications and the kernel.
 */

#ifndef MINIOS_ABI_SPAWN_ACTION_H
#define MINIOS_ABI_SPAWN_ACTION_H

#include <stdint.h>

enum {
    /**
     * @brief Close the file descriptor.
     */
    MINIOS_SPAWN_CLOSE = 1,

    /**
     * @brief Duplicate a descriptor into target.
     */
    MINIOS_SPAWN_DUP2,

    /**
     * @brief Open path as descriptor target.
     */
    MINIOS_SPAWN_OPEN,
};

/**
 * @brief One file action, applied while the child is still private to the spawning syscall.
 */
struct MiniOSSpawnAction {
    /**
     * @brief Close, duplicate or open.
     */
    unsigned operation_;

    /**
     * @brief Descriptor to close or duplicate.
     */
    int fd_;

    /**
     * @brief Destination descriptor for dup2 or open.
     */
    int target_;

    /**
     * @brief Open flags for the open action.
     */
    unsigned flags_;

    /**
     * @brief File creation permission bits for open.
     */
    unsigned mode_;

    /**
     * @brief NUL-terminated pathname for open.
     */
    char path_[128];
};

#endif
