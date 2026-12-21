/**
 * @file world-lighting.h
 * @brief Retain the two radiance fields produced by one world graph.
 */

#ifndef NXR_RENDER_SCENE_IBL_WORLD_LIGHTING_H
#define NXR_RENDER_SCENE_IBL_WORLD_LIGHTING_H

#include <memory>

namespace XOS::Nerion {

class Environment;

/**
 * @brief Immutable sky resources published together by ShaderGraph::CompileWorld.
 * @details A graph independent of camera visibility shares a single environment.
 */
struct WorldLighting {
    /**
     * @brief Radiance seen directly by the camera.
     */
    std::shared_ptr<const Environment> background_;

    /**
     * @brief Radiance for environment sampling, reflection and indirect lighting.
     */
    std::shared_ptr<const Environment> lighting_;
};

}  // namespace XOS::Nerion

#endif
