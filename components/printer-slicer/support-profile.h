/**
 * @file
 * @brief Groups reusable support process settings independently of per-model contact edits.
 */

#ifndef PRINTER_SLICER_SUPPORT_PROFILE_H
#define PRINTER_SLICER_SUPPORT_PROFILE_H

#include "slice-error.h"
#include "support-mode.h"
#include "physics/support-mechanics.h"

#include <cstddef>
#include <optional>

namespace XOS::PrinterSlicer {

/**
 * @brief Selects support placement and geometry with optional expert process controls.
 */
struct SupportProfile {
    /**
     * @brief Enable support deposition for toolpath jobs.
     */
    bool enabled_ = false;
    /**
     * @brief Geometry selection, including regional automatic mixing.
     */
    SupportPattern pattern_ = SupportPattern::LINES;
    /**
     * @brief Surfaces on which a support may start.
     */
    SupportPlacement placement_ = SupportPlacement::BUILD_PLATE;
    /**
     * @brief Number of contact layers retaining the full head geometry.
     */
    std::size_t interface_layers_ = 2;
    /**
     * @brief Overhang threshold measured above horizontal, in degrees.
     */
    double overhang_angle_deg_ = 45.0;
    /**
     * @brief Horizontal and upper vertical clearance from the model, in millimeters.
     */
    double xy_gap_mm_ = 0.35, z_gap_mm_ = 0.20;
    /**
     * @brief Fractional support density, also controlling automatic contact pitch.
     */
    double density_ = 0.25;
    /**
     * @brief Optional measured material and loading data for tree and automatic supports.
     */
    std::optional<SupportMechanics> mechanics_{};
    /**
     * @brief Independent mechanical analysis switch. Calibration activates the default mode.
     */
    SupportPhysicsMode physics_ = SupportPhysicsMode::WHEN_CALIBRATED;

    /**
     * @brief Checks the process and load settings before starting a job.
     * @param lineWidth Nominal printed width in millimeters.
     * @return NONE, or INVALID_OPTIONS identifying the invalid parameter.
     */
    [[nodiscard]] SliceError Validate(double lineWidth) const noexcept;

    /**
     * @brief Creates an enabled mixed-geometry profile with the standard contact settings.
     * @param placement Allowed support foundations.
     * @return Reusable profile that may be applied as-is or adjusted by the caller.
     */
    [[nodiscard]] static constexpr SupportProfile Automatic(
        SupportPlacement placement = SupportPlacement::BUILD_PLATE) noexcept {
        SupportProfile profile;
        profile.enabled_   = true;
        profile.pattern_   = SupportPattern::AUTO;
        profile.placement_ = placement;
        return profile;
    }
};

}

#endif
