/**
 * @file triangle-input.h
 * @brief Non-owning access to packed input arrays during construction.
 */

#ifndef TS_OCCLUSION_TRIANGLE_INPUT_H
#define TS_OCCLUSION_TRIANGLE_INPUT_H

#include "triangle.h"

#include <cstddef>
#include <cstring>

namespace XOS::TS::Detail {

/**
 * @brief A build borrows both arrays until the final packing barrier.
 */
struct TriangleInput {
    /**
     * @brief Local XYZ bit patterns in caller floats or owned words, read only during assembly.
     */
    const void* vertices_;

    /**
     * @brief Zero-based index triples, null only for privately expanded consecutive corners.
     */
    const std::uint32_t* indices_;

    /**
     * @brief Exclusive upper bound for every index used to read vertices_.
     */
    std::size_t vertex_count_;

    /**
     * @brief Number of triangles, each occupying three entries in indices_.
     */
    std::size_t count_;

    /**
     * @brief Loads exactly three floats, including for the final vertex in the buffer.
     * @param index Validated vertex number.
     * @return Local position with no alignment requirement.
     */
    [[nodiscard]] glm::vec3 Vertex(std::size_t index) const noexcept {
        /*
         * The triple may begin at a non-vector-aligned address.
         */
        const auto* xyz = static_cast<const std::byte*>(vertices_) + 3 * index * sizeof(float);
        float       values[3];
        std::memcpy(values, xyz, sizeof(values));
        return {values[0], values[1], values[2]};
    }

    /**
     * @brief Expands one validated index triple without copying the source buffer.
     * @param index Source triangle number.
     * @return Independent triangle payload.
     */
    [[nodiscard]] OcclusionTriangle Load(std::size_t index) const noexcept {
        /*
         * Read the three source indices together before gathering the corners.
         */
        if (!indices_) {
            return {Vertex(3 * index), Vertex(3 * index + 1), Vertex(3 * index + 2)};
        }
        const auto* face = indices_ + 3 * index;
        return {Vertex(face[0]), Vertex(face[1]), Vertex(face[2])};
    }
};

}

#endif
