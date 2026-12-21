/**
 * @file module.h
 * @brief Loader for trusted, position-independent platform modules on the boot volume.
 */

#ifndef MINIOS_DRIVERS_MODULE_H
#define MINIOS_DRIVERS_MODULE_H

namespace XOS::MiniOS {

/**
 * @brief Loads and registers a named boot file at a serialized control point.
 * @param file Immutable volume basename including the .drv extension.
 * @return Zero or negative errno, with the slot released on failure.
 */
[[nodiscard]] int LoadDriver(const char* file) noexcept;

/**
 * @brief Stops delivery, destroys instances and revokes the module's executable mapping.
 * @param name Published driver name.
 * @return Zero or negative errno. Busy modules remain mapped.
 */
[[nodiscard]] int UnloadDriver(const char* name) noexcept;

/**
 * @brief Returns the active module name until unload, or null if the slot is empty.
 */
[[nodiscard]] const char* LoadedDriver() noexcept;

}  // namespace XOS::MiniOS

#endif
