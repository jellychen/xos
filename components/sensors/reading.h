/**
 * @file reading.h
 * @brief Defines the portable measurements returned by a sensor.
 */

#ifndef XOS_SENSORS_READING_H
#define XOS_SENSORS_READING_H

#include "compass.h"
#include "humidity.h"
#include "light-level.h"
#include "orientation.h"
#include "pressure.h"
#include "vector.h"

#include <chrono>
#include <optional>
#include <variant>
#include <vector>

namespace XOS::Sensors {

/**
 * @brief Holds the measurement described by the associated sensor kind.
 * @details Double holds lux or Celsius, bool holds proximity, and Vector holds
 * motion, magnetic field, rotation or tilt (z is zero for tilt). A custom
 * backend defines the format of its vector of double values.
 */
using Sample = std::variant<
    Vector,
    double,
    bool,
    LightLevel,
    Orientation,
    Compass,
    Humidity,
    Pressure,
    std::vector<double>>;

/**
 * @brief A measurement whose timestamp is relative to an unspecified monotonic epoch.
 */
struct Reading {
    /**
     * @brief Monotonic sample time in microseconds. Zero asks the library to stamp receipt.
     */
    std::chrono::microseconds timestamp_{};

    /**
     * @brief Measurement in the units of the sensor kind.
     */
    Sample value_;

    /**
     * @brief Optional magnetic-field calibration in [0, 1].
     */
    std::optional<double> calibration_;

    /**
     * @brief Borrows a measurement of the requested representation.
     * @tparam T One of the types listed in Sample.
     * @return Pointer valid for the lifetime of the sample, or null for a different representation.
     */
    template <class T>
    [[nodiscard]] const T* As() const noexcept {
        return std::get_if<T>(&value_);
    }
};

}  // namespace XOS::Sensors

#endif
