/**
 * @file numerics.h
 * @brief Numerics for halfedge mesh.
 */

#ifndef TS_SURFACE_ALGORITHMS_NUMERICS_H
#define TS_SURFACE_ALGORITHMS_NUMERICS_H

#include "base/require.h"
#include "surface/mat-vec.h"
#include "surface/mesh.h"

#include <Eigen/Sparse>
#include <Eigen/Dense>

namespace XOS::TS::Surface {

/*
 * Double-precision sparse matrices.
 */
using SparseMatrix = Eigen::SparseMatrix<double>;

/*
 * Double-precision diagonal matrices.
 */
using DiagonalMatrix = Eigen::DiagonalMatrix<double, Eigen::Dynamic>;

/*
 * Double-precision dense matrices.
 */
using DenseMatrix = Eigen::MatrixXd;

/*
 * Double-precision triplets.
 */
using Triplet = Eigen::Triplet<double>;

/**
 * @brief Factors the sparse system and solves for all supplied right hand sides.
 * @pre The matrix A has to be sparse, symmetric, and positive definite.
 * @param systemMatrix Sparse matrix of coefficients.
 * @param rightHandSide Right hand side of the system.
 * @return Solution with one column per right hand side.
 * @throws SolverException If factorization or substitution fails.
 */
DenseMatrix CholeskySolve(const SparseMatrix& systemMatrix, const DenseMatrix& rightHandSide);

/**
 * @brief Factors the sparse system and solves for all supplied right hand sides.
 * @pre The matrix A has to be sparse, symmetric, and positive definite.
 * @param systemMatrix Sparse matrix of coefficients.
 * @param rightHandSide Right hand side of the system.
 * @param isConstrained A function returning whether or not X(i) is constrained or not.
 * @param constraints Values prescribed for constrained rows.
 * @return Solution with one column per right hand side.
 * @throws SolverException If factorization or substitution fails.
 */
DenseMatrix CholeskySolve(
    const SparseMatrix&                      systemMatrix,
    const DenseMatrix&                       rightHandSide,
    const std::function<bool(unsigned int)>& isConstrained,
    const DenseMatrix&                       constraints);

/**
 * @brief Constructs a selector matrix for a mesh with N vertices. Returns a matrix built from the
 * rows of the NxN identity matrix that belong to selected vertices.
 * @param mesh The input mesh.
 * @param isSelected A function returning whether or not vertex i is selected or not.
 * @param solution Computed solution.
 */
void SelectorMatrix(
    const Mesh&                        mesh,
    const std::function<bool(Vertex)>& isSelected,
    SparseMatrix&                      solution);

/**
 * @brief Build Mesh from Eigen matrices containing vertex coordinates and triangle indices.
 * @param vertexCoordinates Vertex coordinates.
 * @param triangleIndices Triangle corners in face order.
 * @param mesh The mesh to be build from V and F . The mesh will be cleared.
 */
void MatricesToMesh(
    const Eigen::MatrixXd& vertexCoordinates,
    const Eigen::MatrixXi& triangleIndices,
    Mesh&                  mesh);

/**
 * @brief Convert Mesh to Eigen matrices of vertex coordinates and triangle indices.
 * @param mesh The mesh used to fill V and F .
 * @param vertexCoordinates Vertex coordinates.
 * @param triangleIndices Triangle corners in face order.
 */
void MeshToMatrices(
    const Mesh&      mesh,
    Eigen::MatrixXd& vertexCoordinates,
    Eigen::MatrixXi& triangleIndices);

}

#endif
