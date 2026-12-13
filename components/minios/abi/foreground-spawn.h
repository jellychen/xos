/**
 * @file foreground-spawn.h
 * @brief Extra arguments passed through the three-register native process gate.
 */

#ifndef MINIOS_ABI_FOREGROUND_SPAWN_H
#define MINIOS_ABI_FOREGROUND_SPAWN_H

#include <stdint.h>

namespace XOS::MiniOS::Abi {

/**
 * @brief Borrowed caller addresses valid until the synchronous spawn returns.
 */
struct ForegroundSpawn {
    /**
     * @brief Null-terminated vector of argument strings.
     */
    uintptr_t arguments_;

    /**
     * @brief Optional environment vector.
     */
    uintptr_t environment_;

    /**
     * @brief Optional ordered descriptor actions.
     */
    uintptr_t actions_;

    /**
     * @brief Optional initial process settings.
     */
    uintptr_t attributes_;
};

}  // namespace XOS::MiniOS::Abi

#endif
