/**
 * @file light-source.h
 * @brief World-space authoring parameters for an editor light.
 */
#ifndef NXR_RENDERABLE_LIGHT_SOURCE_H
#define NXR_RENDERABLE_LIGHT_SOURCE_H

#include "../core/color.h"
#include "../core/vec3.h"

namespace XOS::Nerion {

/** @brief Source and aim use the same untransformed world root. */
struct LightSource {
    enum class Kind {
        POINT,
        SPOT,
        DIRECTIONAL,
        AREA
    };
    Kind  kind_ = Kind::POINT;
    Vec3  position_{0, 0, 1};
    Vec3  target_{};
    Color color_{1, 1, 1, 1};
    /** @brief Linear intensity, in candela for inverse-square emitters. */
    float intensity_ = 1;
    /** @brief Spot outer half angle in radians. */
    float cone_     = .6f;
    float penumbra_ = .25f;
    /** @brief Full emitting rectangle in scene units. */
    float width_  = 1;
    float height_ = 1;
};

}
#endif
