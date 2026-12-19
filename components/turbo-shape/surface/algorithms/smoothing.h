/**
 * @file smoothing.h
 * @brief Smoothing for halfedge mesh.
 */

#ifndef TS_SURFACE_ALGORITHMS_SMOOTHING_H
#define TS_SURFACE_ALGORITHMS_SMOOTHING_H

#include "base/require.h"
#include "surface/mat-vec.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface {

/**
 * @brief Computes simultaneous smoothing steps before writing vertex positions.
 * @param mesh Manifold polygon surface with finite positions.
 * @param iterations Number of simultaneous half-steps. Zero leaves the mesh unchanged.
 * @param useUniformLaplace Select equal neighbor weights instead of clamped cotangents.
 * @return True when the solver produced finite coordinates. Connectivity stays unchanged.
 */
[[nodiscard]] bool
TryExplicitSmoothing(Mesh& mesh, unsigned int iterations, bool useUniformLaplace);

/**
 * @brief Applies explicit smoothing while discarding rejected edits.
 * @see TryExplicitSmoothing for the acceptance result.
 * @param mesh The input mesh, modified in place.
 * @param iterations The number of iterations performed.
 * @param useUniformLaplace Use uniform or cotan Laplacian. Default: cotan.
 * @note This algorithm works on general polygon meshes.
 */
void ExplicitSmoothing(Mesh& mesh, unsigned int iterations = 10, bool useUniformLaplace = false);

/**
 * @brief Perform implicit Laplacian smoothing.
 * @details See desbrun_1999_implicit and kazhdan_2012 .
 * @param mesh The input mesh, modified in place.
 * @param timestep The time step taken.
 * @param iterations The number of iterations performed.
 * @param useUniformLaplace Use uniform or cotan Laplacian. Default: cotan.
 * @param rescale Re-center and re-scale model after smoothing. Default: true. \throw
 *     SolverException in case of a failure to solve the linear system.
 * @note This algorithm works on general polygon meshes.
 */
void ImplicitSmoothing(
    Mesh&        mesh,
    Scalar       timestep          = 0.001,
    unsigned int iterations        = 1,
    bool         useUniformLaplace = false,
    bool         rescale           = true);

}

#endif
