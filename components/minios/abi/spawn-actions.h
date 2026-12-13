/**
 * @file spawn-actions.h
 * @brief Fixed-capacity file actions passed by posix_spawn.
 */

#ifndef MINIOS_ABI_SPAWN_ACTIONS_H
#define MINIOS_ABI_SPAWN_ACTIONS_H

#include "abi/spawn-action.h"

#define MINIOS_SPAWN_ACTION_LIMIT 8

/**
 * @brief Ordered file actions with no dynamic allocation in the runtime.
 */
struct MiniOSSpawnActions {
    /**
     * @brief Number of initialized actions.
     */
    unsigned count_;

    /**
     * @brief Actions in execution order.
     */
    struct MiniOSSpawnAction values_[MINIOS_SPAWN_ACTION_LIMIT];
};

#endif
