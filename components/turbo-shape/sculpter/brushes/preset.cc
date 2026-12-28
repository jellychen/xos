/**
 * @file preset.cc
 * @brief Maps the mesh sculpting shelf to native brush settings.
 */

#include "catalog.h"

namespace XOS::TS::Sculpter {

/**
 * @brief Selects tools whose handle is positioned relative to the initial hit.
 * @param tool Active preset.
 * @return True if the stroke must sample its initial coordinates at every step.
 */
bool IsAnchored(Tool tool) noexcept {
    switch (tool) {
    case Tool::THUMB:
    case Tool::GRAB:
    case Tool::GRAB_2D:
    case Tool::GRAB_SILHOUETTE:
    case Tool::ELASTIC_GRAB:
    case Tool::TWIST:
    case Tool::BOUNDARY:
    case Tool::POSE:
    case Tool::GRAB_CLOTH:
    case Tool::GRAB_PLANAR_CLOTH:
    case Tool::GRAB_RANDOM_CLOTH:
    case Tool::BEND_TWIST_CLOTH:
    case Tool::STRETCH_MOVE_CLOTH:
    case Tool::BEND_BOUNDARY_CLOTH:
    case Tool::TWIST_BOUNDARY_CLOTH: return true;
    default:                         return false;
    }
}

/**
 * @brief Exposes the catalog without constructing per-session descriptors.
 * @return Process-lifetime preset records.
 */
std::span<const Preset> Presets() noexcept {
    return kPresets;
}

/**
 * @brief Suppress directionless stamps, including the first contact after a miss.
 * @param tool Active brush.
 * @return True if the brush constructs a local frame from pointer travel.
 */
bool RequiresMotion(Tool tool) noexcept {
    switch (tool) {
    case Tool::SNAKE_HOOK:
    case Tool::ELASTIC_SNAKE_HOOK:
    case Tool::PULL:
    case Tool::NUDGE:
    case Tool::RELAX_PINCH:
    case Tool::RELAX_SLIDE:
    case Tool::CLAY_STRIPS:
    case Tool::CLAY_THUMB:
    case Tool::PINCH:
    case Tool::FILL:
    case Tool::SCRAPE:
    case Tool::SCRAPE_MULTIPLANE:
    case Tool::PLATEAU:
    case Tool::TRIM:
    case Tool::FLATTEN:           return true;
    default:                      return false;
    }
}

/**
 * @brief Accepts asset names containing a trailing space such as Grab Planar Cloth.
 * @param name Brush name supplied by the caller.
 * @return Static record or null when the name is unknown.
 */
const Preset* FindPreset(std::string_view name) noexcept {
    while (name.ends_with(' ')) {
        name.remove_suffix(1);
    }
    for (const auto& preset : kPresets) {
        if (preset.name_ == name) {
            return &preset;
        }
    }
    return nullptr;
}

}
