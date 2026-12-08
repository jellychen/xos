/**
 * @file options.h
 * @brief Defines sensor configuration and its defaults.
 */

#ifndef XOS_SENSORS_OPTIONS_H
#define XOS_SENSORS_OPTIONS_H

#include <cstddef>
#include <optional>

namespace XOS::Sensors {

/**
 * @brief Selects the components included in an acceleration reading.
 */
enum class AccelerationMode {
    /**
     * @brief Measures gravity and user motion together.
     */
    COMBINED,
    /**
     * @brief Measures the estimated gravity vector only.
     */
    GRAVITY,
    /**
     * @brief Measures user motion with gravity removed.
     */
    USER,
};

/**
 * @brief Selects the orientation of the result coordinate system.
 */
enum class Axes {
    /**
     * @brief Preserves the fixed device axes.
     */
    DEVICE,
    /**
     * @brief Uses the screen angle supplied by the application or platform.
     */
    AUTOMATIC,
    /**
     * @brief Uses a fixed angle supplied by the application.
     */
    USER,
};

/**
 * @brief Configures a session. Defaults request the normal sensor behavior.
 */
struct Options {
    /**
     * @brief Requested sampling frequency, or zero for the provider default.
     */
    double rate_hz_ = 0.0;

    /**
     * @brief Maximum number of readings returned by a batch read, between 1 and 4096.
     */
    std::size_t buffer_size_ = 1;

    /**
     * @brief Output-range index. Empty uses the system default.
     */
    std::optional<std::size_t> output_range_;

    /**
     * @brief Motion components for an accelerometer.
     */
    AccelerationMode acceleration_ = AccelerationMode::COMBINED;

    /**
     * @brief Coordinate frame for vector and attitude readings.
     */
    Axes axes_ = Axes::DEVICE;

    /**
     * @brief Counterclockwise display angle or user angle, in multiples of 90 degrees.
     */
    int orientation_degrees_ = 0;

    /**
     * @brief Requests delivery during inactive or suspended app states where supported.
     */
    bool always_on_ = false;

    /**
     * @brief Suppresses consecutive equal values regardless of timestamp.
     */
    bool skip_duplicates_ = false;

    /**
     * @brief Requests calibrated magnetic field measurements.
     */
    bool geo_values_ = false;
};

}  // namespace XOS::Sensors

#endif
