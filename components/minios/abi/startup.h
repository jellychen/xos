/**
 * @file startup.h
 * @brief Native program launch bounds shared by the loader and runtime.
 */

#ifndef MINIOS_ABI_STARTUP_H
#define MINIOS_ABI_STARTUP_H

#include <stddef.h>

namespace XOS::MiniOS::Abi {

/**
 * @brief Maximum arguments or environment entries.
 */
constexpr unsigned kStartupStrings = 12;

/**
 * @brief Maximum bytes per entry, including its terminator.
 */
constexpr size_t kStartupBytes = 96;

/**
 * @brief Maximum pathname storage, including a terminator.
 */
constexpr size_t kExecutablePath = 256;

}  // namespace XOS::MiniOS::Abi

#endif
