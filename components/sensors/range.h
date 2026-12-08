/**
 * @file range.h
 * @brief Describes the limits and accuracy of supported readings.
 */

#ifndef XOS_SENSORS_RANGE_H
#define XOS_SENSORS_RANGE_H

namespace XOS::Sensors {

/**
 * @brief Minimum, maximum and resolution in the units of the advertised quantity.
 */
struct Range {
    /**
     * @brief Smallest supported value.
     */
    double minimum_ = 0.0;

    /**
     * @brief Largest supported value.
     */
    double maximum_ = 0.0;

    /**
     * @brief Resolution of the reading, or zero if unspecified.
     */
    double accuracy_ = 0.0;
};

}  // namespace XOS::Sensors

#endif
