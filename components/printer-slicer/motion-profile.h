/**
 * @file
 * @brief Defines Cartesian acceleration limits used for job duration estimates.
 */

#ifndef PRINTER_SLICER_MOTION_PROFILE_H
#define PRINTER_SLICER_MOTION_PROFILE_H

namespace XOS::PrinterSlicer {

/**
 * @brief Effective machine accelerations in mm/s² and junction deviation in millimeters.
 */
struct MotionProfile {
    /**
     * @brief Effective printing, travel and filament-only acceleration limits.
     */
    double print_acceleration_ = 1000.0, travel_acceleration_ = 2000.0,
           retract_acceleration_ = 1000.0;
    /**
     * @brief Firmware junction deviation. Zero stops at direction changes.
     */
    double junction_deviation_ = 0.02;

    /**
     * @brief Checks every acceleration and the firmware cornering tolerance.
     * @return True for finite values within the supported machine range.
     */
    [[nodiscard]] bool IsValid() const noexcept {
        const auto acceleration = [](double value) { return value > 0.0 && value <= 1e7; };
        return acceleration(print_acceleration_) && acceleration(travel_acceleration_) &&
               acceleration(retract_acceleration_) && junction_deviation_ >= 0.0 &&
               junction_deviation_ <= 100.0;
    }
};

}

#endif
