/**
 * @file lamp.h
 * @brief Store editable punctual and area lighting independently of renderer resources.
 */
#ifndef APP_SR3D_MODEL_LAMP_H
#define APP_SR3D_MODEL_LAMP_H

#include <array>

namespace XOS::Sr3d::Detail {

/** @brief A Z-up light orbit around the model, with sRGB tint and percent energy. */
struct Lamp {
    enum Kind {
        POINT,
        SPOT,
        DIRECTIONAL,
        AREA
    };

    Kind                 kind_      = POINT;
    int                  color_     = 0xffffff;
    int                  energy_    = 100;
    float                azimuth_   = -68;
    float                elevation_ = 28;
    int                  angle_     = 35;
    int                  width_     = 180;
    int                  height_    = 120;
    bool                 hidden_    = false;
    std::array<float, 3> target_{};
    float                distance_ = 380.f;

    /**
     * @brief Initial orbit radius in mm. Zero means the distance has never been edited.
     */
    float reference_ = 0;

    /**
     * @brief Keep the physical light output fixed while moving the emitter.
     * @return Orbit distance at creation, including documents saved before editable ranges.
     */
    [[nodiscard]] float Reference() const noexcept {
        return reference_ > 0 ? reference_ : distance_;
    }

    /**
     * @brief Distribute new lights around the target, with an unobstructed first grip.
     * @param index Zero-based position in this document.
     */
    void Place(int index) noexcept {
        azimuth_ = (112 + index * 137) % 360 - 180;
    }

    /** @brief Compare authored properties for history and renderer invalidation. */
    bool operator==(const Lamp&) const = default;
};

}
#endif
