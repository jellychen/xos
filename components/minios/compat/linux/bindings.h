/**
 * @file bindings.h
 * @brief Registry queries used by the kernel shell.
 */
#ifndef MINIOS_COMPAT_LINUX_BINDINGS_H
#define MINIOS_COMPAT_LINUX_BINDINGS_H
struct platform_driver;

namespace XOS::MiniOS::Detail {
/** @brief Returns a registered driver with the exact supplied name, or null. */
platform_driver* FindLinuxDriver(const char* name) noexcept;
/** @brief Counts active devices owned by a registered driver. */
unsigned LinuxBindingCount(const platform_driver* driver) noexcept;
/** @brief Replays probes waiting on dependencies. */
void RetryLinuxDrivers() noexcept;
}  // namespace XOS::MiniOS::Detail
#endif
