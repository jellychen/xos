/**
 * @file startup.h
 * @brief Bounded kernel copies of process startup arguments and environment.
 */

#ifndef MINIOS_PROCESS_STARTUP_H
#define MINIOS_PROCESS_STARTUP_H

#include <stddef.h>

namespace XOS::MiniOS::Detail {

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

/**
 * @brief Copied data used to lay out the initial thread's user stack.
 */
struct Startup {
    /**
     * @brief argv strings in order.
     */
    char arguments_[kStartupStrings][kStartupBytes];
    /**
     * @brief envp strings in order.
     */
    char environment_[kStartupStrings][kStartupBytes];
    /**
     * @brief Number of live argv pointers.
     */
    unsigned arguments_count_;
    /**
     * @brief Number of live envp pointers.
     */
    unsigned environment_count_;
};

}  // namespace XOS::MiniOS::Detail

#endif
