/**
 * @file curvature.h
 * @brief Curvature for halfedge mesh.
 */

#ifndef TS_SURFACE_ALGORITHMS_CURVATURE_H
#define TS_SURFACE_ALGORITHMS_CURVATURE_H

#include "base/require.h"
#include "surface/mat-vec.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface {

/**
 * @brief Type of curvature to be computed.
 */
enum class Curvature {
    /**
     * @brief Minimum curvature.
     */
    MIN,

    /**
     * @brief Maximum curvature.
     */
    MAX,

    /**
     * @brief Mean curvature.
     */
    MEAN,

    /**
     * @brief Gauss curvature.
     */
    GAUSS,

    /**
     * @brief Largest absolute principal curvature.
     */
    MAX_ABS
};

/**
 * @brief Compute per-vertex Curvature (min,max,mean,Gaussian).
 * @details Curvature values for boundary vertices are interpolated from their interior neighbors.
 * Curvature values can be smoothed. See meyer_2003_discrete and cohen-steiner_2003_restricted for
 * details.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param c Curvature measure to compute at each vertex.
 * @param smoothingSteps Number of smoothing passes.
 * @param useTensor Whether to estimate the curvature tensor.
 * @param useTwoRing Whether to include the second ring of neighbors.
 * @note This algorithm works on general polygon meshes.
 */
void ComputeCurvature(
    Mesh&     mesh,
    Curvature c              = Curvature::MEAN,
    int       smoothingSteps = 0,
    bool      useTensor      = false,
    bool      useTwoRing     = false);

/**
 * @brief Convert curvature values "v:curv" to 1D texture coordinates stored in vertex property
 * "v:tex".
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
void CurvatureToTextureCoordinates(Mesh& mesh);

}

#endif
