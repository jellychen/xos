/**
 * @file reflector-options.h
 * @brief Capture, tint and optional transparency settings for a planar mirror.
 */

#ifndef NXR_RENDER_RENDERABLE_REFLECTOR_OPTIONS_H
#define NXR_RENDER_RENDERABLE_REFLECTOR_OPTIONS_H

#include "reflector-depth-fade.h"
#include "../core/color.h"

#include <optional>

namespace XOS::Nerion {

/**
 * @brief Configure a planar reflection rendered from a virtual camera for each SceneView.
 */
struct ReflectorOptions {
    /**
     * @brief Linear overlay tint. The default is the linear value of sRGB 0x7f7f7f.
     */
    Color color_{0.21223076f, 0.21223076f, 0.21223076f, 1};

    /**
     * @brief Capture dimensions relative to the View, in the interval (0, 1].
     */
    float resolution_scale_{1};

    /**
     * @brief Positive offset to the oblique clipping equation in OpenGL clip units.
     */
    float clip_bias_{};

    /**
     * @brief Requested reflection coverage samples, either one, two, four, or eight.
     */
    unsigned samples_{4};

    /**
     * @brief Enable depth-dependent transparent reflection with a single-sample capture.
     * @details The mesh stays planar under node transforms. Reflection distance is measured
     * along its world-space normal. SSR reads the mirror in beauty depth and omits it from
     * its receiver pass.
     */
    std::optional<ReflectorDepthFade> depth_fade_{};
};

}  // namespace XOS::Nerion
#endif
