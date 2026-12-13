/**
 * @file spawn.h
 * @brief POSIX process creation for registered static ELF executables.
 */

#ifndef MINIOS_USER_SPAWN_H
#define MINIOS_USER_SPAWN_H

#include "abi/spawn-actions.h"
#include "abi/spawn-attributes.h"
#include "user/include/features.h"
#include "user/include/sched.h"
#include "user/include/signal.h"

#include "user/include/sys/types.h"

typedef struct MiniOSSpawnActions    posix_spawn_file_actions_t;
typedef struct MiniOSSpawnAttributes posix_spawnattr_t;

#define POSIX_SPAWN_RESETIDS MINIOS_SPAWN_RESET_IDS
#define POSIX_SPAWN_SETPGROUP MINIOS_SPAWN_SET_GROUP
#define POSIX_SPAWN_SETSIGDEF MINIOS_SPAWN_SET_DEFAULT
#define POSIX_SPAWN_SETSIGMASK MINIOS_SPAWN_SET_MASK
#define POSIX_SPAWN_SETSCHEDPARAM MINIOS_SPAWN_SET_SCHED_PARAM
#define POSIX_SPAWN_SETSCHEDULER MINIOS_SPAWN_SET_SCHED_POLICY
#define POSIX_SPAWN_SETSID MINIOS_SPAWN_SET_SESSION

/**
 * @brief Runs a registered executable as a child process.
 * @param pid Writable process ID result.
 * @param path NUL-terminated executable path in the mounted filesystem.
 * @param actions Optional ordered child descriptor actions.
 * @param attributes Optional initialized process attributes.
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

/**
 * @brief Search the caller PATH and pass envp to the child.
 */
MINIOS_POSIX_EXTERN int posix_spawnp(
    pid_t*                            pid,
    const char*                       file,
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

/**
 * @brief Initializes the default spawn attributes.
 * @param attributes Writable attribute storage.
 * @return Zero or a positive error number.
 */
int posix_spawnattr_init(posix_spawnattr_t* attributes) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Destroys the spawn attributes.
 * @param attributes Initialized spawn attributes.
 * @return Zero or a positive error number.
 */
int posix_spawnattr_destroy(posix_spawnattr_t* attributes) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the spawn flags.
 * @param attributes Initialized spawn attributes.
 * @param value Receives the stored value.
 * @return Zero or a positive error number.
 */
int posix_spawnattr_getflags(const posix_spawnattr_t* attributes, short* value)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Changes the spawn flags.
 * @param attributes Initialized spawn attributes.
 * @param value Value to store, applied when its flag is set.
 * @return Zero or a positive error number.
 */
int posix_spawnattr_setflags(posix_spawnattr_t* attributes, short value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the scheduling policy stored in spawn attributes.
 * @param attributes Initialized spawn attributes.
 * @param policy Receives the stored policy.
 * @return Zero or a positive error number.
 */
int posix_spawnattr_getschedpolicy(const posix_spawnattr_t* attributes, int* policy)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Stores the policy for POSIX_SPAWN_SETSCHEDULER.
 * @param attributes Initialized spawn attributes.
 * @param policy Requested scheduling policy.
 * @return Zero or a positive error number.
 */
int posix_spawnattr_setschedpolicy(posix_spawnattr_t* attributes, int policy) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the static scheduling priority stored in spawn attributes.
 * @param attributes Initialized spawn attributes.
 * @param parameters Receives the stored priority.
 * @return Zero or a positive error number.
 */
int posix_spawnattr_getschedparam(
    const posix_spawnattr_t* attributes,
    struct sched_param*      parameters) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Stores the priority for either of the spawn scheduling flags.
 * @param attributes Initialized spawn attributes.
 * @param parameters Requested priority, validated against the selected policy at spawn.
 * @return Zero or a positive error number.
 */
int posix_spawnattr_setschedparam(
    posix_spawnattr_t*        attributes,
    const struct sched_param* parameters) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the spawn process group.
 * @param attributes Initialized spawn attributes.
 * @param value Receives the stored value.
 * @return Zero or a positive error number.
 */
int posix_spawnattr_getpgroup(const posix_spawnattr_t* attributes, pid_t* value)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Changes the spawn process group.
 * @param attributes Initialized spawn attributes.
 * @param value Value to store, applied when its flag is set.
 * @return Zero or a positive error number.
 */
int posix_spawnattr_setpgroup(posix_spawnattr_t* attributes, pid_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the signals reset to their default disposition.
 * @param attributes Initialized spawn attributes.
 * @param value Receives the stored value.
 * @return Zero or a positive error number.
 */
int posix_spawnattr_getsigdefault(const posix_spawnattr_t* attributes, sigset_t* value)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Changes the signals reset to their default disposition.
 * @param attributes Initialized spawn attributes.
 * @param value Value to store, applied when its flag is set.
 * @return Zero or a positive error number.
 */
int posix_spawnattr_setsigdefault(posix_spawnattr_t* attributes, const sigset_t* value)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the initial blocked signal set.
 * @param attributes Initialized spawn attributes.
 * @param value Receives the stored value.
 * @return Zero or a positive error number.
 */
int posix_spawnattr_getsigmask(const posix_spawnattr_t* attributes, sigset_t* value)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Changes the initial blocked signal set.
 * @param attributes Initialized spawn attributes.
 * @param value Value to store, applied when its flag is set.
 * @return Zero or a positive error number.
 */
int posix_spawnattr_setsigmask(posix_spawnattr_t* attributes, const sigset_t* value)
    MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
