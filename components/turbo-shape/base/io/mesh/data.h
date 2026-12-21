/**
 * @file data.h
 * @brief Stores polygonal exchange data without depending on an editing kernel.
 */

#ifndef TS_BASE_IO_MESH_DATA_H
#define TS_BASE_IO_MESH_DATA_H

#include <cstdint>
#include <vector>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Base {

/**
 * @brief Packed polygon data in source order with optional vertex and corner channels.
 */
struct MeshData {
    /**
     * @brief Positions and optional vertex normals and colors.
     */
    std::vector<glm::vec3> points_, normals_, colors_;

    /**
     * @brief Per-corner texture coordinates in the order of indices.
     */
    std::vector<glm::vec2> uv_;

    /**
     * @brief Face degrees, concatenated face indices and paired loose edge endpoints.
     */
    std::vector<std::uint32_t> sizes_, indices_, lines_;

    /**
     * @brief Tests all channels so an incomplete mesh cannot disappear during export.
     * @return True when there is no mesh information.
     */
    [[nodiscard]] bool Empty() const noexcept {
        return points_.empty() && normals_.empty() && colors_.empty() && uv_.empty() &&
               sizes_.empty() && indices_.empty() && lines_.empty();
    }
};

}

#endif
