/**
 * @file numerics.cc
 * @brief Numerics for halfedge mesh.
 */

#include "numerics.h"

namespace XOS::TS::Surface {

/**
 * @brief Factors the sparse system and solves for all supplied right hand sides.
 * @param systemMatrix Sparse matrix of coefficients.
 * @param b Second operand.
 * @return Solution with one column per right hand side.
 * @throws SolverException If factorization or substitution fails.
 */
DenseMatrix CholeskySolve(const SparseMatrix& systemMatrix, const DenseMatrix& b) {
    Eigen::SimplicialLDLT<SparseMatrix> solver;
    solver.compute(systemMatrix);
    if (solver.info() != Eigen::Success) {
        auto what = std::string{__func__} + ": Failed to factorize linear system.";
        throw SolverException(what);
    }

    const DenseMatrix x = solver.solve(b);
    if (solver.info() != Eigen::Success) {
        auto what = std::string{__func__} + ": Failed to solve linear system.";
        throw SolverException(what);
    }

    return x;
}

/**
 * @brief Factors the sparse system and solves for all supplied right hand sides.
 * @param systemMatrix Sparse matrix of coefficients.
 * @param rightHandSide Right hand side of the system.
 * @param isConstrained Predicate selecting fixed rows.
 * @param constraints Values prescribed for constrained rows.
 * @return Solution with one column per right hand side.
 * @throws SolverException If factorization or substitution fails.
 */
DenseMatrix CholeskySolve(
    const SparseMatrix&                      systemMatrix,
    const DenseMatrix&                       rightHandSide,
    const std::function<bool(unsigned int)>& isConstrained,
    const DenseMatrix&                       constraints) {
    int nConstraints(0);
    for (int i = 0; i < systemMatrix.cols(); ++i) {
        if (isConstrained(i)) {
            ++nConstraints;
        }
    }
    if (!nConstraints) {
        return CholeskySolve(systemMatrix, rightHandSide);
    }

    /*
     * Build index map; n is #dofs.
     */
    int              n = 0;
    std::vector<int> idx(systemMatrix.cols(), -1);
    for (int i = 0; i < systemMatrix.cols(); ++i) {
        if (!isConstrained(i)) {
            idx[i] = n++;
        }
    }

    /*
     * Copy columns for rhs.
     */
    DenseMatrix BB(n, rightHandSide.cols());
    for (int i = 0; i < systemMatrix.cols(); ++i) {
        if (idx[i] != -1) {
            BB.row(idx[i]) = rightHandSide.row(i);
        }
    }

    /*
     * Collect entries for reduced matrix update rhs with constraints.
     */
    std::vector<Triplet> triplets;
    triplets.reserve(systemMatrix.nonZeros());
    for (unsigned int k = 0; k < systemMatrix.outerSize(); k++) {
        for (SparseMatrix::InnerIterator iter(systemMatrix, k); iter; ++iter) {
            const int i = iter.row();
            const int j = iter.col();

            if (idx[i] != -1) {
                if (idx[j] != -1) {
                    triplets.emplace_back(idx[i], idx[j], iter.value());
                } else {
                    BB.row(idx[i]) -= iter.value() * constraints.row(j);
                }
            }
        }
    }
    SparseMatrix AA(n, n);
    AA.setFromTriplets(triplets.begin(), triplets.end());

    /*
     * Factorize system.
     */
    Eigen::SimplicialLDLT<SparseMatrix> solver;
    solver.compute(AA);
    if (solver.info() != Eigen::Success) {
        auto what = std::string{__func__} + ": Failed to factorize linear system.";
        throw SolverException(what);
    }

    /*
     * Solve system.
     */
    const DenseMatrix solutionMatrix = solver.solve(BB);
    if (solver.info() != Eigen::Success) {
        auto what = std::string{__func__} + ": Failed to solve linear system.";
        throw SolverException(what);
    }

    /*
     * Build full-size result vector from solver result (coordinates) and constraints (C).
     */
    DenseMatrix coordinates(rightHandSide.rows(), rightHandSide.cols());
    for (int i = 0; i < systemMatrix.cols(); ++i) {
        coordinates.row(i) = idx[i] == -1 ? constraints.row(i) : solutionMatrix.row(idx[i]);
    }

    return coordinates;
}

/**
 * @brief Performs the selector matrix step for halfedge connectivity.
 * @param mesh Read-only surface mesh.
 * @param isSelected Is selected.
 * @param solution Computed solution.
 */
void SelectorMatrix(
    const Mesh&                        mesh,
    const std::function<bool(Vertex)>& isSelected,
    SparseMatrix&                      solution) {
    std::vector<Triplet> triplets;
    triplets.reserve(mesh.VerticesCount());

    int row = 0;
    for (auto v : mesh.Vertices()) {
        if (isSelected(v)) {
            triplets.emplace_back(row++, v.Index(), 1.0);
        }
    }

    solution.resize(row, mesh.VerticesCount());
    solution.setFromTriplets(triplets.begin(), triplets.end());
}

/**
 * @brief Rebuilds mesh connectivity from coordinate and index matrices.
 * @param vertexCoordinates Vertex coordinates.
 * @param triangleIndices Triangle corners in face order.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
void MatricesToMesh(
    const Eigen::MatrixXd& vertexCoordinates,
    const Eigen::MatrixXi& triangleIndices,
    Mesh&                  mesh) {
    mesh.clear();
    assert(vertexCoordinates.cols() == 3);
    assert(triangleIndices.cols() == 3);

    for (int i = 0; i < vertexCoordinates.rows(); i++) {
        auto p = static_cast<Point>(vertexCoordinates.row(i));
        mesh.AddVertex(p);
    }

    for (int i = 0; i < triangleIndices.rows(); i++) {
        Vertex a(triangleIndices(i, 0));
        Vertex b(triangleIndices(i, 1));
        Vertex c(triangleIndices(i, 2));
        mesh.AddTriangle(a, b, c);
    }
}

/**
 * @brief Exports positions and triangle indices into dense matrices.
 * @param mesh Read-only surface mesh.
 * @param vertexCoordinates Vertex coordinates.
 * @param triangleIndices Triangle corners in face order.
 */
void MeshToMatrices(
    const Mesh&      mesh,
    Eigen::MatrixXd& vertexCoordinates,
    Eigen::MatrixXi& triangleIndices) {
    vertexCoordinates.resize(mesh.VerticesCount(), 3);
    for (auto v : mesh.Vertices()) {
        vertexCoordinates.row(v.Index()) = static_cast<Eigen::Vector3d>(mesh.GetPosition(v));
    }

    triangleIndices.resize(mesh.FacesCount(), 3);
    for (auto f : mesh.Faces()) {
        int  j{0};
        auto i = f.Index();
        for (auto v : mesh.Vertices(f)) {
            triangleIndices(i, j++) = v.Index();
        }
    }
}

}
