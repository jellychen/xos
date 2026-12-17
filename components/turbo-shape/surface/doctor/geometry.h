/**
 * @file geometry.h
 * @brief Shared local measurements used by diagnosis and candidate construction.
 */

#ifndef TS_SURFACE_DOCTOR_GEOMETRY_H
#define TS_SURFACE_DOCTOR_GEOMETRY_H

#include "report.h"
#include "surface/mesh.h"

#include <cmath>

namespace XOS::TS::Surface::Doctor::Detail {

/**
 * @brief Reads one vertex without narrowing double-precision surfaces.
 * @param mesh Source of the position.
 * @param vertex Live vertex.
 * @return Coordinates in model units.
 */
inline glm::dvec3 Position(const Mesh& mesh, Vertex vertex) {
    const auto& p = mesh.GetPosition(vertex);
    return {p[0], p[1], p[2]};
}

/**
 * @brief Tests polygon area and effective altitude relative to the longest side.
 * @param mesh Mesh containing the supplied positions.
 * @param ring Distinct consecutive polygon vertices in boundary order.
 * @param limits Effective thresholds for this model.
 * @return True for short rings, line-like faces and unusable coordinates.
 */
inline bool Degenerate(const Mesh& mesh, const std::vector<Vertex>& ring, const Report& limits) {
    if (ring.size() < 3) {
        return true;
    }
    const auto origin = Position(mesh, ring.front());
    glm::dvec3 area(0), last(0);
    double     longest = 0;
    for (size_t i = 1; i < ring.size(); ++i) {
        const auto current = Position(mesh, ring[i]) - origin;
        const auto side    = current - last;
        longest            = std::max(longest, glm::dot(side, side));
        area += glm::cross(last, current);
        last = current;
    }
    longest              = std::max(longest, glm::dot(last, last));
    const double squared = glm::dot(area, area);
    return !std::isfinite(squared) || squared <= 4 * limits.area_ * limits.area_ ||
           squared <= limits.length_ * limits.length_ * longest;
}

/**
 * @brief Identifies shells whose winding conflicts with their containment depth.
 * @param mesh Closed surface without nonincident contacts.
 * @param report Receives faces needing reversal and zero-volume component representatives.
 */
void CheckShells(const Mesh& mesh, Report& report);

}

#endif
