/**
 * @file corner-normals.h
 * @brief Reuses face directions and local adjacency when rebuilding a polygon soup.
 */

#ifndef TS_SOUP_TESS_CORNER_NORMALS_H
#define TS_SOUP_TESS_CORNER_NORMALS_H

#include "soup/vertex-ranges.h"

#include <cstdint>
#include <span>
#include <vector>

#include <glm/vec3.hpp>

namespace XOS::TS::Detail {

/**
 * @brief Owns scratch arrays for one builder. No source data survives as a cached result.
 */
class CornerNormals final {
public:

    /**
     * @brief Reserves a direction for every triangle before parallel emission.
     * @param count Number of output triangles.
     * @return Writable directions in triangle order, valid until the next resize.
     */
    [[nodiscard]] std::span<glm::vec3> Directions(size_t count) {
        directions_.resize(count);
        return directions_;
    }

    /**
     * @brief Computes angle-weighted normals, optionally splitting crease fans.
     * @param points Original vertex positions.
     * @param indices Triangle corners, remapped only when splitting.
     * @param split Enable edge-connected angular clustering.
     * @param angle Maximum smooth angle in degrees.
     * @param output Positions after crease duplication, empty in smooth mode.
     * @param normals One unit normal per output vertex.
     * @param source Original vertex for each split output.
     */
    void Build(
        std::span<const glm::vec3> points,
        std::vector<uint32_t>&     indices,
        bool                       split,
        float                      angle,
        std::vector<glm::vec3>&    output,
        std::vector<glm::vec3>&    normals,
        std::vector<uint32_t>&     source);

private:

    /**
     * @brief Groups coincident points, treating signed zero as one position.
     * @param points Input vertices in stable source order.
     * @return Number of distinct positions.
     */
    size_t GroupPositions(std::span<const glm::vec3> points);

    /**
     * @brief Block bounds reused for smooth reductions and hard-edge incidence.
     */
    VertexRanges ranges_;

    /**
     * @brief Normalized face directions in triangle order.
     */
    std::vector<glm::vec3> directions_;

    /**
     * @brief Open-addressed position table, reused for the first corner of each fan.
     */
    std::vector<uint32_t> heads_;

    /**
     * @brief Source vertex to position group, empty for unique positions.
     */
    std::vector<uint32_t> groups_;

    /**
     * @brief Successor links in original corner order.
     */
    std::vector<uint32_t> next_;

    /**
     * @brief Number of distinct fans at each position, converted to output offsets.
     */
    std::vector<uint32_t> offsets_;

    /**
     * @brief Per-corner cluster labels for positions with more than one fan.
     */
    std::vector<uint32_t> labels_;

    /**
     * @brief Independent corner angles for the smooth reduction.
     */
    std::vector<float> weights_;
};

}

#endif
