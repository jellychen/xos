/**
 * @file kind.h
 * @brief Defines the sensor types understood by the library.
 */

#ifndef XOS_SENSORS_KIND_H
#define XOS_SENSORS_KIND_H

namespace XOS::Sensors {

/**
 * @brief Selects the physical quantity and its reading representation.
 */
enum class Kind {
    /**
     * @brief Acceleration along the device axes, in meters per second squared.
     */
    ACCELEROMETER,
    /**
     * @brief A qualitative brightness level.
     */
    AMBIENT_LIGHT,
    /**
     * @brief Ambient air temperature, in degrees Celsius.
     */
    AMBIENT_TEMPERATURE,
    /**
     * @brief Heading clockwise from magnetic north, in degrees.
     */
    COMPASS,
    /**
     * @brief Angular velocity along the device axes, in degrees per second.
     */
    GYROSCOPE,
    /**
     * @brief Relative and, if available, absolute humidity.
     */
    HUMIDITY,
    /**
     * @brief Illuminance, in lux.
     */
    LIGHT,
    /**
     * @brief Magnetic field along the device axes, in teslas.
     */
    MAGNETOMETER,
    /**
     * @brief Discrete orientation of the device.
     */
    ORIENTATION,
    /**
     * @brief Ambient pressure, optionally with air temperature.
     */
    PRESSURE,
    /**
     * @brief Whether an object is near the sensing surface.
     */
    PROXIMITY,
    /**
     * @brief Device attitude in Z-X-Y Euler angles, in degrees.
     */
    ROTATION,
    /**
     * @brief Tilt about the X and Y axes, in degrees.
     */
    TILT,
    /**
     * @brief An application-defined sensor identified by its type name.
     */
    CUSTOM,
};

}  // namespace XOS::Sensors

#endif
