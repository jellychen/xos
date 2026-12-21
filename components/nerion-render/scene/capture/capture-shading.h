/**
 * @file capture-shading.h
 * @brief Select the material variant before freezing a world-space scene.
 */

#ifndef NXR_RENDER_SCENE_CAPTURE_CAPTURE_SHADING_H
#define NXR_RENDER_SCENE_CAPTURE_CAPTURE_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Shading semantics for a scene expanded into world-space triangles.
 */
enum class CaptureShading {
    /**
     * @brief Evaluate the material with forward filtering and camera ray semantics.
     */
    FORWARD,

    /**
     * @brief Retain the full path program for arbitrary ray events.
     */
    PATH
};

}  // namespace XOS::Nerion::Detail

#endif
