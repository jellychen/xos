/**
 * @file scene-raster-uniforms.h
 * @brief Common View data consumed by lit and unlit scene fragment shaders.
 */

#ifndef NXR_RENDER_ADAPTER_SCENE_RASTER_UNIFORMS_H
#define NXR_RENDER_ADAPTER_SCENE_RASTER_UNIFORMS_H

#include "fog-uniforms.h"
#include "raster-clipping.h"

namespace XOS::Nerion::Detail {

/**
 * @brief The shared prefix of SceneLighting read by camera fragment shaders.
 */
struct alignas(16) SceneRasterUniforms {
    /**
     * @brief Atmospheric attenuation and depth reconstruction.
     */
    FogUniforms fog_{};

    /**
     * @brief World half-spaces projected into the current camera's clip volume.
     */
    RasterClipping clipping_{};
};

static_assert(sizeof(SceneRasterUniforms) == sizeof(FogUniforms) + sizeof(RasterClipping));

}  // namespace XOS::Nerion::Detail
#endif
