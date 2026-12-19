/**
 * @file interior-diagonal.h
 * @brief Admissible chords for simple polygon rings before any halfedge is allocated.
 */

#ifndef TS_TESSELLATION_INTERIOR_DIAGONAL_H
#define TS_TESSELLATION_INTERIOR_DIAGONAL_H

#include <cstddef>
#include <span>

#include <glm/vec3.hpp>

namespace XOS::TS::Detail {

/**
 * @brief Tests strict visibility in the dominant projection of an oriented simple ring.
 * @param ring Polygon positions in traversal order without a repeated endpoint.
 * @param a First corner index.
 * @param b Second nonadjacent corner index.
 * @return True for a chord inside the face with no intervening vertex or boundary crossing.
 */
[[nodiscard]] bool InteriorDiagonal(std::span<const glm::dvec3> ring, size_t a, size_t b);

}

#endif
