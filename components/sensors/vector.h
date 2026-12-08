/**
 * @file vector.h
 * @brief Defines the numeric components of a motion reading.
 */

#ifndef XOS_SENSORS_VECTOR_H
#define XOS_SENSORS_VECTOR_H

namespace XOS::Sensors {

/**
 * @brief Holds device-axis components in the units of the sensor kind.
 */
struct Vector {
    /**
     * @brief Component about or along the horizontal axis pointing right.
     */
    double x_ = 0.0;

    /**
     * @brief Component about or along the vertical axis pointing up.
     */
    double y_ = 0.0;

    /**
     * @brief Component about or along the axis pointing out of the display.
     */
    double z_ = 0.0;

    /**
     * @brief Compares all three components.
     */
    bool operator==(const Vector&) const = default;
};

}  // namespace XOS::Sensors

#endif
