/**
 * @file humidity.h
 * @brief Defines ambient humidity readings.
 */

#ifndef XOS_SENSORS_HUMIDITY_H
#define XOS_SENSORS_HUMIDITY_H

#include <optional>

namespace XOS::Sensors {

/**
 * @brief Holds relative humidity and optional absolute humidity.
 */
struct Humidity {
    /**
     * @brief Relative humidity in percent.
     */
    double relative_ = 0.0;

    /**
     * @brief Absolute humidity in grams per cubic meter when available.
     */
    std::optional<double> absolute_;

    /**
     * @brief Compares the relative and absolute measurements.
     */
    bool operator==(const Humidity&) const = default;
};

}  // namespace XOS::Sensors

#endif
