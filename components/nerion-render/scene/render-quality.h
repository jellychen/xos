/**
 * @file render-quality.h
 * @brief Selects the default rendering quality of a Scene.
 */

#ifndef NXR_RENDER_SCENE_RENDER_QUALITY_H
#define NXR_RENDER_SCENE_RENDER_QUALITY_H

#include <cstdint>

namespace XOS::Nerion {

/**
 * @brief Scene preset passed to Scene::SetRenderQuality.
 * @details Authored Scene and View effect settings take precedence over these defaults.
 */
enum class RenderQuality : std::uint8_t {
    /**
     * @brief Use the base raster pipeline and the effects explicitly enabled by the application.
     */
    NORMAL,

    /**
     * @brief Add temporal indirect lighting, contact occlusion and rough reflection defaults.
     */
    HIGH,
};

}  // namespace XOS::Nerion
#endif
