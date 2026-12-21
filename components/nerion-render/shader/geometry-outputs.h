/**
 * @file geometry-outputs.h
 * @brief Named outputs of a geometry input node in a shader graph.
 */

#ifndef NXR_NERION_RENDER_SHADER_GEOMETRY_OUTPUTS_H
#define NXR_NERION_RENDER_SHADER_GEOMETRY_OUTPUTS_H

#include "shader-node.h"

namespace XOS::Nerion {

/**
 * @brief Links from one Geometry node, valid in its originating node pool.
 * @details Vector outputs use world coordinates. Both normals face the incident ray.
 */
struct GeometryOutputs {
    /**
     * @brief World position at the current surface, in scene units.
     */
    ShaderLink position_;

    /**
     * @brief Interpolated unit normal before any branch-specific bump mapping.
     */
    ShaderLink normal_;

    /**
     * @brief Oriented unit face normal, independent of smooth shading.
     */
    ShaderLink true_normal_;

    /**
     * @brief Unit direction toward the preceding vertex or the viewing direction for a camera hit.
     */
    ShaderLink incoming_;

    /**
     * @brief One for the back of a primitive and zero for the front, before orienting normals.
     */
    ShaderLink backfacing_;

    /**
     * @brief Perspective-correct barycentric weights of corners zero and one, followed by zero.
     */
    ShaderLink parametric_;

    /**
     * @brief Generated direction around the object's local Z axis, projected onto the surface.
     */
    ShaderLink tangent_;

    /**
     * @brief Smoothed vertex curvature in path tracing, or one half in the forward pass.
     */
    ShaderLink pointiness_;

    /**
     * @brief One stable value per connected component in path tracing, or zero in rasterization.
     */
    ShaderLink random_per_island_;
};

}  // namespace XOS::Nerion

#endif
