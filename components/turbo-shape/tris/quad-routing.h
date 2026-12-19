/**
 * @file quad-routing.h
 * @brief Shared cell tests and edge rotations for the interior of an audited scan.
 */

#ifndef TS_TRIS_QUAD_ROUTING_H
#define TS_TRIS_QUAD_ROUTING_H

#include "quad-resample.h"

#include <algorithm>
#include <cmath>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {

/**
 * @brief Computes a unit normal from both diagonals.
 * @param points Current grid coordinates.
 * @param q Four cyclic indices.
 * @return Consistently oriented patch normal.
 */
[[nodiscard]] inline Vec CellNormal(const std::vector<Vec>& points, const Quad& q) {
    return glm::normalize(glm::cross(points[q[2]] - points[q[0]], points[q[3]] - points[q[1]]));
}

/**
 * @brief Checks each corner against its patch orientation at output precision.
 * @param points Proposed grid positions.
 * @param q Candidate cell.
 * @param normal Reference normal before projection.
 * @return Smallest signed corner sine, or zero for a collapsed or flipped cell.
 */
[[nodiscard]] inline double CornerBound(const std::vector<Vec>& points, const Quad& q, Vec normal) {
    double minimum = 1.;
    for (int j = 0; j < 4; ++j) {
        const Vec    a = glm::vec3(points[q[j]]);
        const Vec    b = glm::vec3(points[q[(j + 1) % 4]]);
        const Vec    c = glm::vec3(points[q[(j + 2) % 4]]);
        const Vec    u = b - a, v = c - b;
        const double projection = glm::dot(glm::cross(u, v), normal);
        if (!(projection > 0)) {
            return 0;
        }
        minimum = std::min(minimum, projection / std::sqrt(glm::dot(u, u) * glm::dot(v, v)));
    }
    return minimum;
}

/**
 * @brief Rotates diagonals of six-sided patches and reverts colliding edits.
 * @pre The mesh is closed, consists entirely of quads and has no feature locks.
 * @param source Original triangle projector.
 * @param points Positions of the candidate mesh.
 * @param cells Quad connectivity, synchronized with the output.
 * @param output Independent mesh that is still subject to the full geometric audit.
 * @param strips Test all three-cell tilings instead of rotating a single shared edge.
 * @return True when a new layout is available for fitting.
 */
[[nodiscard]] bool RotateEdges(
    const TriangleProjector& source,
    std::vector<Vec>&        points,
    std::vector<Quad>&       cells,
    Soup&                    output,
    bool                     strips = false);

}

#endif
