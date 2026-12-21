/**
 * @file geometry.h
 * @brief Read-only view of indexed or expanded triangle payloads in one owned word array.
 */

#ifndef TS_OCCLUSION_GEOMETRY_H
#define TS_OCCLUSION_GEOMETRY_H

#include "triangle.h"

#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>

namespace XOS::TS::Detail {

/**
 * @brief Reconstructs local corners without aliasing integer indices as floating-point data.
 * @details A face stores either three vertex indices or nine original coordinate words.
 * Keeping source ordinals separate avoids fetching identifiers for visibility queries.
 */
struct Geometry {
    /**
     * @brief First index triple or expanded corner triple in leaf traversal order.
     */
    const std::uint32_t* faces_;

    /**
     * @brief Owned XYZ words for shared vertices, null for inline triangle coordinates.
     */
    const std::uint32_t* vertices_;

    /**
     * @brief Original face numbers, null when traversal order equals submission order.
     */
    const std::uint32_t* ids_;

    /**
     * @brief Counter of published lazy nodes, null for a completely constructed hierarchy.
     */
    std::atomic<std::uint32_t>* built_;

    /**
     * @brief Splits the contiguous buffer into the read-only spans needed by a query.
     * @param data Owned geometry words valid for the complete traversal.
     * @param count Number of active faces.
     * @param indexed True for a shared XYZ table following all index triples.
     * @param permuted True when the first count words contain the original ordinals.
     * @param built Shared lazy node counter, null for eager traversal.
     */
    Geometry(
        const std::uint32_t*        data,
        std::size_t                 count,
        bool                        indexed,
        bool                        permuted,
        std::atomic<std::uint32_t>* built) noexcept
        : faces_(data + count),
          vertices_(indexed ? data + 4 * count : nullptr),
          ids_(permuted ? data : nullptr),
          built_(built) {
    }

    /**
     * @brief Reads a packed coordinate triple without padding or alignment requirements.
     * @param words First of three words holding the bit representations of float coordinates.
     * @return Original local coordinates, including signed zeros.
     */
    [[nodiscard]] static glm::vec3 Position(const std::uint32_t* words) noexcept {
        return {
            std::bit_cast<float>(words[0]),
            std::bit_cast<float>(words[1]),
            std::bit_cast<float>(words[2])};
    }

    /**
     * @brief Gathers a face from adjacent index triples or from its inline corners.
     * @param index Packed triangle number.
     * @return Three local corners in their original winding order.
     */
    [[nodiscard]] OcclusionTriangle Load(std::size_t index) const noexcept {
        if (vertices_) {
            /*
             * Widen offsets before multiplying so 32-bit indices cover large vertex arrays.
             */
            const auto* face = faces_ + 3 * index;
            return {
                Position(vertices_ + 3 * std::size_t(face[0])),
                Position(vertices_ + 3 * std::size_t(face[1])),
                Position(vertices_ + 3 * std::size_t(face[2]))};
        }

        /*
         * Sparse submissions retain only referenced corners.
         */
        const auto* xyz = faces_ + 9 * index;
        return {Position(xyz), Position(xyz + 3), Position(xyz + 6)};
    }

    /**
     * @brief Recovers the caller's original triangle ordinal after optional reordering.
     * @param index Packed triangle number.
     * @return Zero-based index in the submitted face list.
     */
    [[nodiscard]] std::uint32_t Source(std::uint32_t index) const noexcept {
        return ids_ ? ids_[index] : index;
    }
};

}

#endif
