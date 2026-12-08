/**
 * @file backend.h
 * @brief Defines the extension point for native and application sensor providers.
 */

#ifndef XOS_SENSORS_BACKEND_H
#define XOS_SENSORS_BACKEND_H

#include "options.h"
#include "reader.h"
#include "sensor-info.h"

#include <memory>
#include <vector>

namespace XOS::Sensors {

/**
 * @brief Discovers sensors and opens independent streams.
 * @details Implement this interface to expose custom hardware or deterministic readings.
 */
class Backend {
public:

    /**
     * @brief Releases provider resources.
     */
    virtual ~Backend() = default;

    /**
     * @brief Discovers the sensors currently known to this provider.
     * @return A snapshot of available sensors, or a discovery error.
     */
    [[nodiscard]] virtual Result<std::vector<SensorInfo>> Discover() const = 0;

    /**
     * @brief Opens a previously discovered sensor.
     * @param info Descriptor from this provider.
     * @param options Validated session configuration.
     * @return An owned, active stream, or an error with no stream.
     */
    [[nodiscard]] virtual Result<std::unique_ptr<Reader>> Open(
        const SensorInfo& info,
        const Options&    options) const = 0;
};

/**
 * @brief Selects the provider compiled for the current system.
 * @return A process-lifetime provider, safe to call from independent sessions.
 */
[[nodiscard]] const Backend& SystemBackend() noexcept;

}  // namespace XOS::Sensors

#endif
