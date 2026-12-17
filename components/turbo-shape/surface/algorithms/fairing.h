/**
 * @file fairing.h
 * @brief Fairing for halfedge mesh.
 */

#ifndef TS_SURFACE_ALGORITHMS_FAIRING_H
#define TS_SURFACE_ALGORITHMS_FAIRING_H

#include "base/require.h"
#include "surface/mat-vec.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface {

/**
 * @brief Minimizes the area of the inserted patch with a fixed boundary.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
void MinimizeArea(Mesh& mesh);

/**
 * @brief Reduces curvature variation across the inserted patch.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
void MinimizeCurvature(Mesh& mesh);

/**
 * @brief Smooths the selected region under the prescribed constraints.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param k Component index.
 */
void Fair(Mesh& mesh, unsigned int k = 2);

}

#endif
