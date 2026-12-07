/**
 * @file spawn.h
 * @brief POSIX process creation for registered static ELF executables.
 */

#ifndef MINIOS_USER_SPAWN_H
#define MINIOS_USER_SPAWN_H

#include "abi/spawn-actions.h"
#include "user/include/features.h"

#include "user/include/sys/types.h"

typedef struct MiniOSSpawnActions    posix_spawn_file_actions_t;
typedef struct MiniOSSpawnAttributes posix_spawnattr_t;

/**
 * @brief Runs a registered executable as a child process.
 * @param pid Writable process ID result.
 * @param path NUL-terminated executable path in the mounted filesystem.
 * @param actions Optional ordered child descriptor actions.
 * @param attributes Null to use the default process attributes.
 * @param argv Null-terminated vector of argument strings.
 * @param envp Null or a terminated array of environment strings.
 * @return Zero or an error number returned directly.
 */
MINIOS_POSIX_EXTERN int posix_spawn(
    pid_t*                            pid,
    const char*                       path,
    const posix_spawn_file_actions_t* actions,
    const posix_spawnattr_t*          attributes,
    char* const                       argv[],
    char* const                       envp[]) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_BEGIN

/**
 * @brief Initializes a POSIX file action list.
 * @param actions Writable action container.
 * @return Zero or a positive error.
 */
int posix_spawn_file_actions_init(posix_spawn_file_actions_t* actions) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Releases resources owned by the action list.
 * @param actions Initialized action container.
 * @return Zero or a positive error.
 */
int posix_spawn_file_actions_destroy(posix_spawn_file_actions_t* actions) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Appends an action closing a descriptor in the child.
 * @param actions Initialized action container.
 * @param fd Descriptor to close.
 * @return Zero or a positive error.
 */
int posix_spawn_file_actions_addclose(posix_spawn_file_actions_t* actions, int fd)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Appends an action duplicating a descriptor in the child.
 * @param actions Initialized action container.
 * @param fd Source descriptor.
 * @param target Destination descriptor.
 * @return Zero or a positive error.
 */
int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t* actions, int fd, int target)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Appends an action opening a path as the named child descriptor.
 * @param actions Initialized action container.
 * @param fd Destination descriptor.
 * @param path Borrowed path copied before this call returns.
 * @param flags Open flags.
 * @param mode Creation permissions.
 * @return Zero or a positive error.
 */
int posix_spawn_file_actions_addopen(
    posix_spawn_file_actions_t* actions,
    int                         fd,
    const char*                 path,
    int                         flags,
    mode_t                      mode) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
