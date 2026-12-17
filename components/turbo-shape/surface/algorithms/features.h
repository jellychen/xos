/**
 * @file features.h
 * @brief Features for halfedge mesh.
 */

#ifndef TS_SURFACE_ALGORITHMS_FEATURES_H
#define TS_SURFACE_ALGORITHMS_FEATURES_H

#include "base/require.h"
#include "surface/mat-vec.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface {

/**
 * @brief Mark edges with dihedral angle larger than angle as feature.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param angle Rotation or opening angle in radians.
 * @return The number of feature edges detected.
 */
size_t DetectFeatures(Mesh& mesh, Scalar angle);

/**
 * @brief Mark all boundary edges as features.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @return The number of boundary edges detected.
 */
size_t DetectBoundary(Mesh& mesh);

/**
 * @brief Clear feature and boundary edges.
 * @details Sets all "e:feature" and "v:feature" properties to false.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @note This does not remove the corresponding property arrays.
 */
void ClearFeatures(Mesh& mesh);

}

#endif
