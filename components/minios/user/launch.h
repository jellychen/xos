/**
 * @file launch.h
 * @brief Internal PATH candidate interface. Setup failures must not retry.
 */

#ifndef MINIOS_USER_LAUNCH_H
#define MINIOS_USER_LAUNCH_H

#include "user/include/spawn.h"

namespace XOS::MiniOS::User {

int SpawnCandidate(
    pid_t*                            pid,
    const char*                       path,
    const posix_spawn_file_actions_t* actions,
    const posix_spawnattr_t*          attributes,
    char* const                       argv[],
    char* const                       envp[]) noexcept;
}  // namespace XOS::MiniOS::User

#endif
