/**
 * @file sensor-info.h
 * @brief Describes one available sensor and its capabilities.
 */

#ifndef XOS_SENSORS_SENSOR_INFO_H
#define XOS_SENSORS_SENSOR_INFO_H

#include "kind.h"
#include "range.h"

#include <optional>
#include <string>
#include <vector>

namespace XOS::Sensors {

/**
 * @brief Identifies capabilities that can vary by sensor.
 */
enum class Feature {
    /**
     * @brief The library can return a batch of readings.
     */
    BUFFERING,
    /**
     * @brief The provider can keep delivering while the app is inactive.
     */
    ALWAYS_ON,
    /**
     * @brief Consecutive duplicate values can be suppressed.
     */
    SKIP_DUPLICATES,
    /**
     * @brief The provider supports calibrated magnetic measurements.
     */
    GEO_VALUES,
    /**
     * @brief The opening angle of a light sensor is known.
     */
    FIELD_OF_VIEW,
    /**
     * @brief Gravity or user acceleration can be selected separately.
     */
    ACCELERATION_MODE,
    /**
     * @brief The reading can be adjusted for the display orientation.
     */
    AXES_ORIENTATION,
    /**
     * @brief Temperature is available along with pressure.
     */
    PRESSURE_TEMPERATURE,
    /**
     * @brief The rotation has an external heading reference.
     */
    ROTATION_Z,
    /**
     * @brief The tilt zero point can be calibrated.
     */
    TILT_CALIBRATION,
};

/**
 * @brief Identifies a provider endpoint and describes its capabilities.
 */
struct SensorInfo {
    /**
     * @brief Type and units of the reading.
     */
    Kind kind_ = Kind::CUSTOM;

    /**
     * @brief Provider identifier. Unique for this kind.
     */
    std::string id_;

    /**
     * @brief Human-readable name.
     */
    std::string description_;

    /**
     * @brief Application-defined type name for a custom sensor.
     */
    std::string type_;

    /**
     * @brief Whether the system prefers this sensor for its kind or custom type.
     */
    bool is_default_ = false;

    /**
     * @brief Known sampling rate ranges in hertz. Empty means unspecified.
     */
    std::vector<Range> rates_;

    /**
     * @brief Known output ranges in the units of the reading.
     */
    std::vector<Range> output_ranges_;

    /**
     * @brief Light sensor field of view in degrees, when available.
     */
    std::optional<double> field_of_view_;

    /**
     * @brief Optional capabilities advertised by the provider.
     */
    std::vector<Feature> features_;

    /**
     * @brief Checks for a capability. The feature parameter names the capability to test.
     */
    [[nodiscard]] bool Supports(Feature feature) const noexcept;
};

}  // namespace XOS::Sensors

#endif
