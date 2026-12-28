/**
 * @file brush-profile.h
 * @brief Per-tool preferences within one sculpt document.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_BASE_BRUSH_PROFILE_H
#define APP_SR3D_COMPONENTS_MODULE_BASE_BRUSH_PROFILE_H

#include "app/sr3d/model/sculpt-catalog.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Store only settings that change with the active tool.
 * @details Radius and strength belong to the document, including during temporary smoothing.
 */
struct BrushProfile {
    /**
     * @brief Stamp spacing and radial falloff, in percent.
     */
    int spacing_ = 20;
    int falloff_ = 55;
    /**
     * @brief Reverse the effect, constrain the surface, lock borders and refine adaptively.
     */
    bool invert_        = false;
    bool surface_only_  = true;
    bool lock_boundary_ = false;
    bool adaptive_      = false;
    /**
     * @brief Stroke stabilization and local refinement controls.
     */
    int stabilizer_ = 0;
    int density_    = 25;
    /**
     * @brief Modulate the shared strength and radius with tablet pressure.
     */
    bool pressure_strength_ = true;
    bool pressure_radius_   = false;

    /**
     * @brief Compare the tool-specific settings for the reset action.
     * @param other Reference profile for this tool.
     * @return True when all tool-specific settings match.
     */
    bool operator==(const BrushProfile& other) const = default;
};

/**
 * @brief Seed independent per-document parameters in rail order.
 * @return Editable copies, using integer percentages for the numeric controls.
 */
[[nodiscard]] constexpr auto DefaultBrushProfiles() noexcept {
    /*
     * Keep the rail's stable IDs independent of the engine preset order.
     */
    std::array<BrushProfile, kBrushes.size()> profiles{};
    for (size_t i = 0; i < profiles.size(); ++i) {
        const auto& preset             = TS::Sculpter::kPresets[static_cast<size_t>(kBrushes[i])];
        profiles[i].spacing_           = preset.spacing_;
        profiles[i].pressure_strength_ = preset.pressure_strength_;
        profiles[i].pressure_radius_   = preset.pressure_radius_;
    }
    return profiles;
}

/**
 * @brief Immutable reference for resetting just the selected brush.
 */
inline constexpr auto kBrushDefaults = DefaultBrushProfiles();
}
#endif
