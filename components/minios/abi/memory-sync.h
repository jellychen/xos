/**
 * @file memory-sync.h
 * @brief Validation shared by the native memory synchronization entry points.
 */

#ifndef MINIOS_ABI_MEMORY_SYNC_H
#define MINIOS_ABI_MEMORY_SYNC_H

#include <stdint.h>

namespace XOS::MiniOS::Abi {

constexpr unsigned kMsAsync      = 1;
constexpr unsigned kMsInvalidate = 2;
constexpr unsigned kMsSync       = 4;

/**
 * @brief Requires exactly one of synchronous and asynchronous operation.
 * @param flags Complete user flag word, including any unrecognized high bits.
 * @return True for a recognized mode with optional cache invalidation.
 */
[[nodiscard]] constexpr bool ValidMemorySync(uintptr_t flags) noexcept {
    const auto mode = flags & ~uintptr_t{kMsInvalidate};
    return mode == kMsAsync || mode == kMsSync;
}

}  // namespace XOS::MiniOS::Abi

#endif
