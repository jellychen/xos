/**
 * @file triangularization.h
 * @brief Triangularization for halfedge mesh.
 */

#ifndef TS_SURFACE_ALGORITHMS_TRIANGULARIZATION_H
#define TS_SURFACE_ALGORITHMS_TRIANGULARIZATION_H

#include "base/require.h"
#include "surface/mat-vec.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface {

/**
 * @brief Triangulate all faces in mesh by applying Triangulate().
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
void Triangulate(Mesh& mesh);

/**
 * @brief Triangulate the Face f .
 * @details Triangulate n-gons into n-2 triangles. Finds the triangulation that minimizes the sum
 * of squared triangle areas. See liepa_2003_filling for details.
 * @pre The input face is manifold
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param f Face handle in the active mesh.
 * @note This algorithm works on general polygon meshes. \throw InvalidInputException in case the
 * input precondition is violated.
 */
void Triangulate(Mesh& mesh, Face f);

}

#endif
