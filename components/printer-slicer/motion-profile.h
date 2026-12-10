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
};

}

#endif
