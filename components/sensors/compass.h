/**
 * @file compass.h
 * @brief Defines a magnetic heading and its calibration.
 */

#ifndef XOS_SENSORS_COMPASS_H
#define XOS_SENSORS_COMPASS_H

#include <optional>

namespace XOS::Sensors {

/**
 * @brief Reports a heading relative to magnetic north.
 */
struct Compass {
    /**
     * @brief Clockwise heading in degrees in [0, 360).
     */
    double azimuth_ = 0.0;

    /**
     * @brief Optional quality from 0 (poor) to 1 (fully calibrated).
     */
    std::optional<double> calibration_;

    /**
     * @brief Compares the heading and calibration.
     */
    bool operator==(const Compass&) const = default;
};

}  // namespace XOS::Sensors

#endif
