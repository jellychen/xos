/**
 * @file hole-filling.h
 * @brief Hole filling for halfedge mesh.
 */

#ifndef TS_SURFACE_ALGORITHMS_HOLE_FILLING_H
#define TS_SURFACE_ALGORITHMS_HOLE_FILLING_H

#include "base/require.h"
#include "surface/mat-vec.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface {

/**
 * @brief Fill the hole specified by halfedge h.
 * @details Close simple holes (boundary loops of manifold vertices) by first filling the hole with
 * an angle/area-minimizing triangulation, followed by isometric remeshing, and finished by
 * curvature-minimizing fairing of the filled-in patch. See liepa_2003_filling for details.
 * @pre The specified halfedge is valid.
 * @pre The specified halfedge is a boundary halfedge.
 * @pre The specified halfedge is not adjacent to a non-manifold hole. \throw InvalidInputException
 * in case on of the input preconditions is violated.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param h Halfedge handle in the active mesh.
 */
void FillHole(Mesh& mesh, Halfedge h);

}

#endif
