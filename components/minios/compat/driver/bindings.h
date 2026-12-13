/**
 * @file bindings.h
 * @brief Registry queries used by the kernel shell.
 */

#ifndef MINIOS_COMPAT_DRIVER_BINDINGS_H
#define MINIOS_COMPAT_DRIVER_BINDINGS_H
struct platform_driver;

namespace XOS::MiniOS::Detail {

/**
 * @brief Returns a registered driver with the exact supplied name, or null.
 */
platform_driver* FindCompatDriver(const char* name) noexcept;

/**
 * @brief Counts active devices owned by a registered driver.
 */
unsigned CompatBindingCount(const platform_driver* driver) noexcept;

/**
 * @brief Replays probes waiting on dependencies.
 */
void RetryCompatDrivers() noexcept;
}  // namespace XOS::MiniOS::Detail

#endif
