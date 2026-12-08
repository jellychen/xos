/**
 * @file pressure.h
 * @brief Defines ambient pressure readings.
 */

#ifndef XOS_SENSORS_PRESSURE_H
#define XOS_SENSORS_PRESSURE_H

#include <optional>

namespace XOS::Sensors {

/**
 * @brief Holds ambient pressure and optional air temperature.
 */
struct Pressure {
    /**
     * @brief Pressure in pascals.
     */
    double pascals_ = 0.0;

    /**
     * @brief Air temperature in degrees Celsius when available.
     */
    std::optional<double> temperature_;

    /**
     * @brief Compares pressure and temperature.
     */
    bool operator==(const Pressure&) const = default;
};

}  // namespace XOS::Sensors

#endif
