/**
 * @file vertex.h
 * @brief Vertex attributes for triangle mesh rendering.
 */

#ifndef NXR_RENDER_SCENE_VERTEX_H
#define NXR_RENDER_SCENE_VERTEX_H

#include "../core/vec2.h"
#include "../core/vec3.h"

namespace XOS::Nerion {

/**
 * @brief Geometry-local position, UV and optional surface frame.
 */
struct Vertex {
    /**
     * @brief Position in geometry-local space.
     */
    Vec3 position_;

    /**
     * @brief Texture coordinate with a top-left origin.
     */
    Vec2 uv_;

    /**
     * @brief Geometry-local normal. A zero vector requests a flat triangle normal.
     */
    Vec3 normal_;

    /**
     * @brief Geometry-local tangent along increasing U, when available.
     */
    Vec3 tangent_;

    /**
     * @brief Sign of the bitangent, ±1. Zero requests a tangent frame derived from UVs.
     */
    float tangent_sign_{};
};

}  // namespace XOS::Nerion
#endif
