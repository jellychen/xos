/**
 * @file fairing.cc
 * @brief Fairing for halfedge mesh.
 */

#include "fairing.h"

#include "laplace.h"

namespace XOS::TS::Surface {

/**
 * @brief Minimizes the area of the inserted patch with a fixed boundary.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
void MinimizeArea(Mesh& mesh) {
    Fair(mesh, 1);
}

/**
 * @brief Reduces curvature variation across the inserted patch.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
void MinimizeCurvature(Mesh& mesh) {
    Fair(mesh, 2);
}

/**
 * @brief Smooths the selected region under the prescribed constraints.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param k Component index.
 */
void Fair(Mesh& mesh, unsigned int k) {
    /*
     * Get & add properties.
     */
    auto vselected = mesh.GetVertexProperty<bool>("v:selected");
    auto vlocked   = mesh.AddVertexProperty<bool>("fairing:locked");
    auto cleanup   = [&]() { mesh.RemoveVertexProperty(vlocked); };

    /*
     * Check whether some vertices are selected.
     */
    bool noSelection = true;
    if (vselected) {
        for (auto v : mesh.Vertices()) {
            if (vselected[v]) {
                noSelection = false;
                break;
            }
        }
    }

    /*
     * Lock k locked boundary rings.
     */
    for (auto v : mesh.Vertices()) {
        /*
         * Lock boundary.
         */
        if (mesh.IsBoundary(v)) {
            vlocked.Set(v, true);

            /*
             * Lock one-ring of boundary.
             */
            if (k > 1) {
                for (auto vv : mesh.Vertices(v)) {
                    vlocked.Set(vv, true);

                    /*
                     * Lock two-ring of boundary.
                     */
                    if (k > 2) {
                        for (auto vvv : mesh.Vertices(vv)) {
                            vlocked.Set(vvv, true);
                        }
                    }
                }
            }
        }
    }

    /*
     * Lock un-selected and isolated vertices.
     */
    for (auto v : mesh.Vertices()) {
        if (!noSelection && !vselected[v]) {
            vlocked.Set(v, true);
        }

        if (mesh.IsIsolated(v)) {
            vlocked.Set(v, true);
        }
    }

    /*
     * We need locked vertices as boundary constraints.
     */
    bool somethingLocked = false;
    for (auto v : mesh.Vertices()) {
        if (vlocked[v]) {
            somethingLocked = true;
            break;
        }
    }
    if (!somethingLocked) {
        cleanup();
        auto what = std::string{__func__} + ": Missing boundary constraints.";
        throw InvalidInputException(what);
    }

    const int n = mesh.VerticesCount();

    /*
     * Build (zero) right-hand side B.
     */
    DenseMatrix B(n, 3);
    B.setZero();

    /*
     * Positions will be used as constraints.
     */
    DenseMatrix coordinates;
    CoordinatesToMatrix(mesh, coordinates);

    /*
     * Build matrix.
     */
    SparseMatrix laplacian;
    LaplaceMatrix(mesh, laplacian, true);
    DiagonalMatrix massMatrix;
    MassMatrix(mesh, massMatrix);
    DiagonalMatrix invM         = massMatrix.inverse();
    SparseMatrix   systemMatrix = laplacian;
    for (unsigned int i = 1; i < k; ++i) {
        systemMatrix = laplacian * invM * systemMatrix;
    }
    B = massMatrix * B;

    /*
     * Solve system.
     */
    auto isLocked = [&](unsigned int i) { return vlocked[Vertex(i)]; };
    coordinates   = CholeskySolve(systemMatrix, B, isLocked, coordinates);

    /*
     * Copy solution.
     */
    MatrixToCoordinates(coordinates, mesh);

    /*
     * Remove properties.
     */
    cleanup();
}

}
