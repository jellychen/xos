/**
 * @file launch.h
 * @brief Internal PATH candidate interface. Setup failures must not retry.
 */

#ifndef MINIOS_USER_LAUNCH_H
#define MINIOS_USER_LAUNCH_H

#include "user/include/spawn.h"

namespace XOS::MiniOS::User {

/**
 * @brief Tries one spawn candidate while preserving the origin of errors.
 * @param pid Receives the child identifier on success.
 * @param path Executable path.
 * @param actions Optional descriptor actions.
 * @param attributes Optional initial process attributes.
 * @param argv Null-terminated argument strings.
 * @param envp Optional environment strings.
 * @return Zero, a positive lookup error or a negative setup error.
 */
int SpawnCandidate(
    pid_t*                            pid,
    const char*                       path,
    const posix_spawn_file_actions_t* actions,
    const posix_spawnattr_t*          attributes,
    char* const                       argv[],
    char* const                       envp[]) noexcept;
}  // namespace XOS::MiniOS::User

#endif
