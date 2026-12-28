/**
 * @file intersections.h
 * @brief Independently checks contact between nonincident triangles of a finished surface.
 */

#ifndef BENCHMARK_FONT_INTERSECTIONS_H
#define BENCHMARK_FONT_INTERSECTIONS_H

#include "components/font/mesh.h"

namespace XOS::Font::Test {

/**
 * @brief Sweep triangle boxes and test all candidates with separating axes.
 * @param mesh Finite surface with valid indices.
 * @return True for a contact or crossing between triangles without a common vertex.
 * @throws std::bad_alloc If the triangle boxes cannot be allocated.
 * @throws std::length_error If the surface exceeds container capacity.
 */
[[nodiscard]] bool HasIntersection(const Mesh& mesh);

}

#endif
