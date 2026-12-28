/**
 * @file light-preview.h
 * @brief Distinguish transient lighting from the command that commits the edit.
 */
#ifndef APP_SR3D_EVENT_LIGHT_PREVIEW_H
#define APP_SR3D_EVENT_LIGHT_PREVIEW_H

#include "command.h"
#include "app/sr3d/model/lighting.h"
#include <algorithm>

namespace XOS::Sr3d::Detail {

/** @brief Immutable copy for a live preview or an explicit cancellation. */
struct LightPreview {
    Lighting lighting_;
    /**
     * @brief Only direct manipulation mirrors draft values back to the passive inspector.
     */
    int handle_ = -1;
    /** @brief Keep the rotation slider passive during a direct panorama gesture. */
    bool from_panorama_ = false;
};

/**
 * @brief Apply an absolute slider position identically for live updates and commits.
 * @param rig Destination lighting snapshot.
 * @param selected Lamp index, or -1 for an environment-only change.
 * @param command Parameter to edit.
 * @param value Requested integer in degrees or percent.
 */
inline void SetLightValue(Lighting& rig, int selected, Command command, int value) {
    if ((command == Command::IBL_ROTATION || command == Command::IBL_ENERGY) && !rig.panorama_) {
        return;
    }
    if (command == Command::IBL_ROTATION) {
        rig.ibl_on_   = true;
        rig.rotation_ = std::clamp(value, 0, 360);
    } else if (command == Command::POWER || command == Command::IBL_ENERGY) {
        if (command == Command::IBL_ENERGY) {
            rig.ibl_on_ = true;
        }
        auto& energy = command == Command::POWER ? rig.energy_ : rig.ibl_energy_;
        energy       = std::clamp(value, 0, 300);
    } else {
        if (selected < 0 || selected >= static_cast<int>(rig.lamps_.size())) {
            return;
        }
        auto& lamp = rig.lamps_[selected];
        switch (command) {
        case Command::LIGHT_ENERGY:    lamp.energy_ = std::clamp(value, 0, 500); break;
        case Command::LIGHT_HEADING:   lamp.azimuth_ = std::clamp(value, -180, 180); break;
        case Command::LIGHT_ELEVATION: lamp.elevation_ = std::clamp(value, -90, 90); break;
        case Command::LIGHT_DISTANCE:  {
            if (lamp.kind_ == Lamp::DIRECTIONAL) {
                return;
            }
            const float reference = lamp.Reference();
            lamp.distance_        = static_cast<float>(std::clamp(value, 1, 100000000));
            lamp.reference_       = lamp.distance_ == reference ? 0.f : reference;
            break;
        }
        case Command::LIGHT_WIDTH:
        case Command::LIGHT_HEIGHT:
            if (lamp.kind_ != Lamp::AREA) {
                return;
            }
            (command == Command::LIGHT_WIDTH ? lamp.width_ : lamp.height_) =
                std::clamp(value, 1, 5000);
            break;
        case Command::LIGHT_CONE:
            if (lamp.kind_ != Lamp::SPOT) {
                return;
            }
            lamp.angle_ = std::clamp(value, 1, 85);
            break;
        default: return;
        }
    }
    rig.enabled_ = true;
}

}
#endif
