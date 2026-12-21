/**
 * @file morton.h
 * @brief Spatial permutation for triangle lists with poor input locality.
 */

#ifndef TS_OCCLUSION_MORTON_H
#define TS_OCCLUSION_MORTON_H

#include "node.h"
#include "triangle-input.h"

namespace XOS::TS::Detail {

/**
 * @brief Sorts triangle centroids using parallel stable radix passes.
 * @param mesh Validated local triangles, borrowed for the duration of the call.
 * @param low Component-wise minimum of referenced vertices.
 * @param high Component-wise maximum of referenced vertices.
 * @param nodes Unpublished nodes receiving one group of sixteen sorted keys per bottom node.
 * @param data Destination geometry array with at least four words per face.
 * @param parallel Permit independent worker stripes.
 * @details The low 32 bits of each output key hold the source triangle ordinal.
 */
void SortMorton(
    const TriangleInput& mesh,
    glm::vec3            low,
    glm::vec3            high,
    OcclusionNode*       nodes,
    std::uint32_t*       data,
    bool                 parallel) noexcept;

/**
 * @brief Permutes a retained snapshot without allocating a second geometry buffer.
 * @param mesh Validated snapshot pointing into data.
 * @param low Minimum referenced local coordinates.
 * @param high Maximum referenced local coordinates.
 * @param nodes Reserved node storage used for temporary keys and columns.
 * @param data Final geometry buffer, including the ordinal map.
 * @param parallel Allow independent chunks to execute concurrently.
 */
void SortStored(
    const TriangleInput& mesh,
    glm::vec3            low,
    glm::vec3            high,
    OcclusionNode*       nodes,
    std::uint32_t*       data,
    bool                 parallel) noexcept;

}

#endif
