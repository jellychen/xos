/**
 * @file
 * @brief Defines one reusable printer model and installed nozzle variant.
 */

#ifndef PRINTER_SLICER_MACHINE_PROFILE_H
#define PRINTER_SLICER_MACHINE_PROFILE_H

#include "gcode-options.h"
#include "motion-profile.h"

#include <string>

namespace XOS::PrinterSlicer {

/**
 * @brief Stores hardware capabilities separately from spool identity and model edits.
 */
struct MachineProfile {
    /**
     * @brief Stable model key shared across physical units of this variant.
     */
    std::string model_{};

    /**
     * @brief Installed nozzle diameter in mm.
     */
    double nozzle_diameter_mm_ = 0.4;

    /**
     * @brief Optional device limits in degrees Celsius. A zero bed limit denotes no heater.
     */
    unsigned max_nozzle_c_ = 500, max_bed_c_ = 150;

    /**
     * @brief Bed, accepted filament diameter, travel, retraction and hardware flow limits.
     * Temperature commands come from the selected filament profile.
     */
    GcodeOptions gcode_{};

    /**
     * @brief Motion parameters used for duration estimates and support optimization.
     */
    MotionProfile motion_{};
};

}

#endif
