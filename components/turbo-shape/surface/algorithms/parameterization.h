/**
 * @file parameterization.h
 * @brief Parameterization for halfedge mesh.
 */

#ifndef TS_SURFACE_ALGORITHMS_PARAMETERIZATION_H
#define TS_SURFACE_ALGORITHMS_PARAMETERIZATION_H

#include "base/require.h"
#include "surface/mat-vec.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface {

/**
 * @brief Solves conformal UVs without triangulating the caller’s polygon storage.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param mustHasBoundary True when the caller has already checked the boundary.
 * @throws InvalidInputException When distinct boundary anchors cannot be chosen.
 * @throws SolverException If factorization or coordinate recovery fails.
 */
void LscmParameterization(Mesh& mesh, bool mustHasBoundary = false);

}

#endif
