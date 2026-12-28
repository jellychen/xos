/**
 * @file supports.h
 * @brief Declares reconstruction of analytic supports and stitched planar facets.
 * @details C++20 adaptation of SolidCore meshfit and faceted exchange. See solid/NOTICE.
 */

#ifndef TS_SOLID_MESH_SUPPORTS_H
#define TS_SOLID_MESH_SUPPORTS_H

#include "facets.h"

namespace XOS::TS::Solid::Detail::Fit {

/**
 * @brief Attempts a bounded extrusion along the dominant face-normal directions.
 * @param mesh Closed, embedded triangle component.
 * @param tolerance Allowed fitting deviation in mm.
 * @param allowRound Whether a chordal loop may be promoted to a circle.
 * @param walls Layout for a complete cylindrical wall.
 * @return Validated exact prism, cylinder or tube, or an empty handle.
 */
[[nodiscard]] Body
Analytic(const MeshRepair& mesh, double tolerance, bool allowRound, RoundWalls walls);

/**
 * @brief Floods coplanar triangles and joins their common interior edges.
 * @param mesh Closed oriented source component.
 * @return Checked faceted body, or a failed handle.
 */
[[nodiscard]] Body Faceted(const MeshRepair& mesh);

/**
 * @brief Handles source fins and needles before manifold validation.
 * @param mesh Welded working mesh.
 * @param tolerance Source tolerance in mm.
 * @return True when at least one surface triangle remains.
 */
[[nodiscard]] bool Prepare(MeshRepair& mesh, double tolerance);

}

#endif
