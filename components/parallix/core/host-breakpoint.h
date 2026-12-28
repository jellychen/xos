/**
 * @file host-breakpoint.h
 * @brief Interrupt the executing host worker at a recorded breakpoint.
 */

#ifndef PARALLIX_CORE_HOST_BREAKPOINT_H
#define PARALLIX_CORE_HOST_BREAKPOINT_H

#include <csignal>

#if defined(_MSC_VER)
#include <intrin.h>
#endif

namespace XOS::Parallix::Detail {

/**
 * @brief Notify a debugger synchronously on the current thread.
 * @warning Without a debugger or a trap handler this can terminate the process.
 */
inline void HostBreakpoint() noexcept {
#if defined(_MSC_VER)
    __debugbreak();
#elif defined(SIGTRAP)
    std::raise(SIGTRAP);
#elif defined(__clang__)
    __builtin_debugtrap();
#else
    __builtin_trap();
#endif
}

}  // namespace XOS::Parallix::Detail

#endif
