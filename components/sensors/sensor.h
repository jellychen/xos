/**
 * @file sensor.h
 * @brief Provides discovery, one-shot reads, and reusable sensor sessions.
 */

#ifndef XOS_SENSORS_SENSOR_H
#define XOS_SENSORS_SENSOR_H

#include "backend.h"
#include "system-support.h"

#include <functional>
#include <memory>
#include <string_view>

namespace XOS::Sensors {

/**
 * @brief Discovers sensors and adds capabilities supplied by the library itself.
 * @param backend Provider to query. Defaults to the current operating system.
 * @return The available sensors or a typed discovery error.
 */
[[nodiscard]] Result<std::vector<SensorInfo>> ListSensors(const Backend& backend = SystemBackend());

/**
 * @brief Checks whether the provider reports an endpoint for a built-in sensor kind.
 * @param kind Sensor kind to look up.
 * @param backend Provider to query. Defaults to the current operating system.
 * @return True for an advertised endpoint, false if missing, or a discovery error.
 * @details This check does not start the hardware or verify authorization.
 */
[[nodiscard]] Result<bool> HasSensor(Kind kind, const Backend& backend = SystemBackend());

/**
 * @brief Looks up the default endpoint and its capabilities.
 * @param kind Built-in sensor kind.
 * @param backend Provider to query. Defaults to the current operating system.
 * @return Descriptor of the selected endpoint, or a discovery or not-found error.
 */
[[nodiscard]] Result<SensorInfo> GetSensorInfo(Kind kind, const Backend& backend = SystemBackend());

/**
 * @brief Opens the default sensor and confirms that it can deliver a valid reading.
 * @param kind Sensor kind to check.
 * @param timeout Maximum wait for the first sample after opening, up to 24 hours.
 * @param options Configuration to verify.
 * @return Success, or the actual error such as missing hardware, permission or timeout.
 * @details The OS can prompt for access when opening the device. The session closes on return.
 */
[[nodiscard]] Result<void> CheckSensor(
    Kind                      kind,
    std::chrono::milliseconds timeout = std::chrono::seconds(1),
    const Options&            options = {});

/**
 * @brief Reads one sample from the default sensor of a given kind.
 * @param kind Physical quantity to read.
 * @param timeout Maximum time to wait for a sample after opening, up to 24 hours.
 * @param options Settings for this read.
 * @return A measurement or the reason one could not be obtained.
 */
[[nodiscard]] Result<Reading> ReadSensor(
    Kind                      kind,
    std::chrono::milliseconds timeout = std::chrono::seconds(1),
    const Options&            options = {});

/**
 * @brief Owns a single sensor session. Start once, then call Poll or Read as needed.
 * @details A session and its callbacks are confined to one thread. Independent sessions can
 * run concurrently. Destruction stops the stream and releases native resources.
 */
class Sensor final {
public:

    /**
     * @brief Receives a sample and returns true to accept it or continue watching.
     * @details The sample reference is valid only during the callback. Callbacks may call Stop().
     * Operations that need an active read loop or change its settings return BUSY during delivery.
     */
    using Callback = std::function<bool(const Reading&)>;

    /**
     * @brief Selects a built-in sensor kind or a custom kind.
     * @param kind Kind to open.
     * @param backend Borrowed provider that must outlive the session.
     */
    explicit Sensor(Kind kind, const Backend& backend = SystemBackend()) noexcept;

    /**
     * @brief Stops the active stream before releasing the session.
     */
    ~Sensor();

    /**
     * @brief Opens the default sensor, or an exact identifier if given.
     * @param options Requested settings. Active sessions can be reopened after Stop.
     * @param identifier Optional identifier from ListSensors.
     * @return Success, or the reason the stream could not be opened.
     */
    [[nodiscard]] Result<void> Start(const Options& options = {}, std::string_view identifier = {});

    /**
     * @brief Opens a custom sensor by type name, with optional exact identifier.
     * @param type Nonempty type name reported by the custom provider.
     * @param options Requested settings.
     * @param identifier Optional identifier from ListSensors.
     * @return Success, or the reason the stream could not be opened.
     */
    [[nodiscard]] Result<void> StartCustom(
        std::string_view type,
        const Options&   options    = {},
        std::string_view identifier = {});

    /**
     * @brief Releases the active stream. Safe to call repeatedly.
     */
    void Stop() noexcept;

    /**
     * @brief Checks whether the stream is open.
     * @return True while the current stream is active.
     */
    [[nodiscard]] bool IsRunning() const noexcept;

    /**
     * @brief Borrows the selected sensor descriptor.
     * @return Pointer valid until Stop, a fatal error, or destruction. Null before opening.
     */
    [[nodiscard]] const SensorInfo* GetInfo() const noexcept;

    /**
     * @brief Borrows the latest accepted sample.
     * @return Pointer valid until the next accepted reading, orientation or calibration change,
     * or Stop. Null before the first applicable reading.
     */
    [[nodiscard]] const Reading* GetLatest() const noexcept;

    /**
     * @brief Replaces the sample filter.
     * @param filter Invoked on valid readings. Return false to drop a sample. Empty clears it.
     * @return Success or a resource error. The current filter is retained on failure.
     */
    [[nodiscard]] Result<void> SetFilter(const Callback& filter);

    /**
     * @brief Updates the display angle used by automatic axes mode.
     * @param degrees Counterclockwise angle, in multiples of 90.
     * @return Success or an invalid argument or session error.
     */
    [[nodiscard]] Result<void> SetDisplayOrientation(int degrees);

    /**
     * @brief Sets the current tilt to zero for subsequent readings.
     * @return Success, or a session, feature or missing-reading error.
     */
    [[nodiscard]] Result<void> CalibrateTilt();

    /**
     * @brief Consumes at most one available sample without waiting.
     * @return An accepted reading, an empty value when none is available, or an error. An error
     * deferred by ReadBatch is returned once before accessing the stream again.
     */
    [[nodiscard]] Result<std::optional<Reading>> Poll();

    /**
     * @brief Waits for the next accepted reading.
     * @param timeout Maximum wait, between zero and 24 hours.
     * @return A reading, the failure that ended the wait, or TIMEOUT when no sample arrived.
     * @details Transient failures are retried within the timeout. Zero performs one attempt.
     */
    [[nodiscard]] Result<Reading> Read(std::chrono::milliseconds timeout = std::chrono::seconds(1));

    /**
     * @brief Waits for a sample, then drains immediately available samples up to buffer_size_.
     * @param timeout Maximum time to wait for the first reading, up to 24 hours.
     * @return A nonempty batch or the failure before its first reading.
     * @details If a later poll fails, the batch retains its accepted readings. The next
     * Poll() reports the failure, unless Stop() or a successful Start() resets the session.
     */
    [[nodiscard]] Result<std::vector<Reading>> ReadBatch(
        std::chrono::milliseconds timeout = std::chrono::seconds(1));

    /**
     * @brief Delivers readings on the calling thread until the handler returns false.
     * @param handler Receives each reading. Returning false ends delivery successfully.
     * @param timeout Maximum wait between accepted readings, up to 24 hours.
     * @return Success or the first reading or callback error.
     */
    [[nodiscard]] Result<void> Watch(
        const Callback&           handler,
        std::chrono::milliseconds timeout = std::chrono::seconds(1));

private:

    /**
     * @brief Opens the selected stream and commits state only after native setup succeeds.
     * @param type Custom type name, or empty for a built-in type.
     * @param options Requested configuration.
     * @param identifier Optional exact identifier.
     * @return Success or a typed discovery, configuration or open error.
     */
    [[nodiscard]] Result<void>
    Open(std::string_view type, const Options& options, std::string_view identifier);

    /**
     * @brief Attempts one poll and indicates whether it consumed a provider sample.
     * @param consumed Set for delivered samples and samples discarded by the session.
     * @return A valid reading, an empty result or a typed failure.
     */
    [[nodiscard]] Result<std::optional<Reading>> PollOne(bool& consumed);

    /**
     * @brief Fixed kind and borrowed provider shared across successive sessions.
     */
    Kind           kind_;
    const Backend& backend_;

    /**
     * @brief Active options, endpoint and native stream.
     */
    Options                   options_;
    std::optional<SensorInfo> info_;
    std::unique_ptr<Reader>   reader_;

    /**
     * @brief Most recently accepted sample, last uncalibrated tilt and reference zero.
     */
    std::optional<Reading> latest_;
    std::optional<Vector>  raw_tilt_;
    Vector                 zero_tilt_;

    /**
     * @brief Diagnostic held after a partial batch has delivered its valid readings.
     */
    std::optional<Error> deferred_error_;

    /**
     * @brief Optional reading predicate and reentrancy guard.
     */
    Callback filter_;
    bool     in_callback_ = false;
};

}  // namespace XOS::Sensors

#endif
