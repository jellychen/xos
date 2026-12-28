/**
 * @file planar-union.h
 * @brief Triangulates overlapping planar display regions with a common constrained mesh.
 * @details Adapted from SolidCore solidcore-tess. See solid/NOTICE.
 */

#ifndef TS_SOLID_TESSELLATION_PLANAR_UNION_H
#define TS_SOLID_TESSELLATION_PLANAR_UNION_H

#include "planar-mesh.h"

namespace XOS::TS::Solid {

/**
 * @brief Fills the union of regions using the largest absolute-area loop of each as its outline.
 * @param regions Groups of planar loops, with optional repeated closing points.
 * @return Counterclockwise material triangles, original vertices followed by used crossings, or an
 * empty failure. Boundary pinches are refused.
 */
[[nodiscard]] PlanarMesh TriangulateUnion(
    std::span<const std::vector<std::vector<glm::dvec2>>> regions);

}

#endif
