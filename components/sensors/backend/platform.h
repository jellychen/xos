/**
 * @file platform.h
 * @brief Describes the two functions supplied by a selected operating system backend.
 */

#ifndef XOS_SENSORS_BACKEND_PLATFORM_H
#define XOS_SENSORS_BACKEND_PLATFORM_H

#include "../backend.h"

namespace XOS::Sensors::Detail {

#if defined(XOS_SENSORS_WEB)
/**
 * @brief Checks the current browser context without constructing any sensors.
 * @return True when at least one supported constructor is exposed.
 */
[[nodiscard]] bool HasWebSensors() noexcept;
#endif

/**
 * @brief Enumerates endpoints from the host operating system.
 * @return An owned list or the failure from the platform service.
 */
[[nodiscard]] Result<std::vector<SensorInfo>> DiscoverPlatform();

/**
 * @brief Starts one native endpoint.
 * @param info Descriptor returned by DiscoverPlatform.
 * @param options Validated session settings.
 * @return An owned reader or a native setup error.
 */
[[nodiscard]] Result<std::unique_ptr<Reader>> OpenPlatform(
    const SensorInfo& info,
    const Options&    options);

}  // namespace XOS::Sensors::Detail

#endif
