/**
 * @file
 * @brief Defines reusable single-extruder printer and filament settings.
 */

#ifndef PRINTER_SLICER_PRINTER_PROFILE_H
#define PRINTER_SLICER_PRINTER_PROFILE_H

#include "filament-profile.h"
#include "machine-profile.h"
#include "process-profile.h"
#include "slice-error.h"

#include <string>

namespace XOS::PrinterSlicer {

/**
 * @brief Owns one machine and material setup independently of model-specific edits.
 * @details The identifiers are optional for simulation. Keep the profile alongside
 * the job for physical comparisons. Labels are never interpreted as machine commands.
 */
struct PrinterProfile {
    /**
     * @brief Independently reusable hardware, material and geometry presets.
     */
    MachineProfile  machine_{};
    FilamentProfile filament_{};
    ProcessProfile  process_{};

    /**
     * @brief Optional physical unit and spool IDs. Neither is a network address.
     */
    std::string device_id_{}, spool_id_{};

    /**
     * @brief Resolves the firmware commands and lower of the two throughput limits.
     * @return Machine defaults with material-specific values applied.
     */
    [[nodiscard]] GcodeOptions Gcode() const noexcept;

    /**
     * @brief Resolves the nominal bead width for this setup.
     * @return Explicit width or a nozzle-based starting value in mm.
     */
    [[nodiscard]] double LineWidth() const noexcept {
        return process_.line_width_mm_ == 0.0 ? machine_.nozzle_diameter_mm_ * 1.125
                                              : process_.line_width_mm_;
    }

    /**
     * @brief Resolves the regular layer height for this setup.
     * @return Explicit height or a nozzle-based starting value in mm.
     */
    [[nodiscard]] double LayerHeight() const noexcept {
        return process_.layer_height_mm_ == 0.0 ? machine_.nozzle_diameter_mm_ * 0.5
                                                : process_.layer_height_mm_;
    }

    /**
     * @brief Validates the machine, material and resolved layer geometry before applying them.
     * @return NONE on success or a field-specific INVALID_OPTIONS error.
     */
    [[nodiscard]] SliceError Validate() const noexcept;

    /**
     * @brief Compares recorded physical unit, nozzle and spool identities for paired trials.
     * @param other Profile recorded for the other job.
     * @return False for unknown identities, invalid settings or different hardware or stock.
     */
    [[nodiscard]] bool SameHardwareAndSpool(const PrinterProfile& other) const noexcept;
};

}

#endif
