/**
 * @file light-environment.h
 * @brief Shared image-based lighting resources for editor scenes.
 */
#ifndef NXR_RENDERABLE_LIGHT_ENVIRONMENT_H
#define NXR_RENDERABLE_LIGHT_ENVIRONMENT_H

#include "../scene/ibl/environment.h"

namespace XOS::Nerion {

/** @brief HDR panoramas, independent of the background. */
enum class LightEnvironment {
    STUDIO,
    DAWN,
    FOREST
};

/**
 * @brief Retrieve a lazily prefiltered Y-up environment shared by all views.
 * @param preset Studio panels, low warm sunlight or cool canopy illumination.
 * @return Immutable diffuse and specular radiance.
 */
[[nodiscard]] std::shared_ptr<const Environment> LightingMap(LightEnvironment preset);

}
#endif
