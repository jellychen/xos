/**
 * @file laplace.h
 * @brief Laplace for halfedge mesh.
 */

#ifndef TS_SURFACE_ALGORITHMS_LAPLACE_H
#define TS_SURFACE_ALGORITHMS_LAPLACE_H

#include "base/require.h"
#include "surface/mat-vec.h"
#include "surface/mesh.h"
#include "numerics.h"

namespace XOS::TS::Surface {

/**
 * @brief Assembles the uniform mass matrix.
 * @param mesh Read-only surface mesh.
 * @param massMatrix Mass matrix.
 */
void UniformMassMatrix(const Mesh& mesh, DiagonalMatrix& massMatrix);

/**
 * @brief Assembles the uniform laplace matrix.
 * @param mesh Read-only surface mesh.
 * @param massMatrix Mass matrix.
 */
void UniformLaplaceMatrix(const Mesh& mesh, SparseMatrix& massMatrix);

/**
 * @brief Assembles the global mass matrix.
 * @param mesh Read-only surface mesh.
 * @param massMatrix Mass matrix.
 */
void MassMatrix(const Mesh& mesh, DiagonalMatrix& massMatrix);

/**
 * @brief Assembles the global laplace matrix.
 * @param mesh Read-only surface mesh.
 * @param laplacian Laplacian.
 * @param clamp Flag controlling clamp.
 */
void LaplaceMatrix(const Mesh& mesh, SparseMatrix& laplacian, bool clamp = false);

/**
 * @brief Assembles the global gradient matrix.
 * @param mesh Read-only surface mesh.
 * @param gradientMatrix Gradient matrix.
 */
void GradientMatrix(const Mesh& mesh, SparseMatrix& gradientMatrix);

/**
 * @brief Assembles the global divergence matrix.
 * @param mesh Read-only surface mesh.
 * @param diagonal Diagonal.
 */
void DivergenceMatrix(const Mesh& mesh, SparseMatrix& diagonal);

/**
 * @brief Stores vertex coordinates in dense matrix rows.
 * @param mesh Read-only surface mesh.
 * @param coordinates Coordinates.
 */
void CoordinatesToMatrix(const Mesh& mesh, DenseMatrix& coordinates);

/**
 * @brief Updates mesh positions from the rows of the coordinate matrix.
 * @param coordinates Coordinates.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
void MatrixToCoordinates(const DenseMatrix& coordinates, Mesh& mesh);

}

#endif
