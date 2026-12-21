/**
 * @file view.h
 * @brief Borrows indexed geometry for mesh encoding without copying the owning model.
 */

#ifndef TS_BASE_IO_MESH_VIEW_H
#define TS_BASE_IO_MESH_VIEW_H

#include <cstdint>
#include <span>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Detail::Model {

/**
 * @brief Read-only mesh ranges valid for the duration of an encoder call.
 */
struct MeshView {
    /**
     * @brief Source points, vertex normals and colors.
     */
    std::span<const glm::vec3> points_, normals_, colors_;

    /**
     * @brief Optional corner and vertex UV channels. Corner values take precedence.
     */
    std::span<const glm::vec2> uv_, vertex_uv_;

    /**
     * @brief Face degrees, packed indices, loose line endpoints and optional face offsets.
     */
    std::span<const std::uint32_t> sizes_, indices_, lines_, starts_;
};

}

#endif
