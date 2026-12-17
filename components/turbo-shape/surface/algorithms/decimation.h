/**
 * @file decimation.h
 * @brief Decimation for halfedge mesh.
 */

#ifndef TS_SURFACE_ALGORITHMS_DECIMATION_H
#define TS_SURFACE_ALGORITHMS_DECIMATION_H

#include "base/require.h"
#include "surface/mat-vec.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface {

/**
 * @brief Collapses admissible edges in order of increasing quadric error.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param nVertices Number of vertices.
 * @param aspectRatio Aspect ratio.
 * @param edgeLength Edge length.
 * @param maxValence Max valence.
 * @param normalDeviation Normal deviation.
 * @param hausdorffError Hausdorff error.
 * @param seamThreshold Seam threshold.
 * @param seamAngleDeviation Seam angle deviation.
 */
void Decimate(
    Mesh&        mesh,
    unsigned int nVertices,
    Scalar       aspectRatio        = 0.0,
    Scalar       edgeLength         = 0.0,
    unsigned int maxValence         = 0,
    Scalar       normalDeviation    = 0.0,
    Scalar       hausdorffError     = 0.0,
    Scalar       seamThreshold      = 1e-2,
    Scalar       seamAngleDeviation = 1);

}

#endif
