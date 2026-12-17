/**
 * @file smoothing.cc
 * @brief Smoothing for halfedge mesh.
 */

#include "smoothing.h"

#include "misc.h"
#include "laplace.h"

namespace XOS::TS::Surface {

namespace {

/**
 * @brief Computes the explicit update on a private, validated working copy.
 * @param mesh Mesh receiving the simultaneous position changes.
 * @param iterations Number of update passes.
 * @param useUniformLaplace Whether to use uniform Laplacian weights.
 * @return False if the solver produced invalid coordinates.
 */
bool Smooth(Mesh& mesh, unsigned int iterations, bool useUniformLaplace) {
    /*
     * Sparse rows use physical vertex indices. Compact only a private copy when
     * deletion left holes, then scatter positions back to their original slots.
     */
    if (mesh.VerticesSize() != mesh.VerticesCount()) {
        auto        compact = mesh.MakeSnapshot();
        std::string key     = "v:smoothing:source";
        while (compact->HasVertexProperty(key)) {
            key.push_back('_');
        }
        auto slots = compact->AddVertexProperty<Vertex>(key);
        for (auto v : compact->Vertices()) {
            slots.Set(v, v);
        }
        compact->GarbageCollection();
        if (!Smooth(*compact, iterations, useUniformLaplace)) {
            return false;
        }
        const auto source = compact->GetVertexProperty<Vertex>(key);
        for (auto v : compact->Vertices()) {
            mesh.SetPosition(source[v], compact->GetPosition(v));
        }
        return true;
    }

    /*
     * Laplace matrix (clamp negative cotan weights to zero).
     */
    SparseMatrix laplacian;
    if (useUniformLaplace) {
        UniformLaplaceMatrix(mesh, laplacian);
    } else {
        LaplaceMatrix(mesh, laplacian, true);
    }

    /*
     * A row scale subsumes the boundary selector and diagonal normalization.
     * Keep the original product order and pin rows with no effective neighbors.
     */
    const Eigen::VectorXd diagonal = laplacian.diagonal();
    std::vector<double>   scale(mesh.VerticesSize());
    for (auto v : mesh.Vertices()) {
        const double weight = diagonal[v.Index()];
        if (!mesh.IsBoundary(v) && weight < 0) {
            scale[v.Index()] = -0.5 * (1.0 / weight);
        }
    }
    for (int column = 0; column < laplacian.outerSize(); ++column) {
        for (SparseMatrix::InnerIterator entry(laplacian, column); entry; ++entry) {
            entry.valueRef() *= scale[entry.row()];
        }
    }

    /*
     * Copy vertex coordinates to matrix.
     */
    DenseMatrix coordinates;
    CoordinatesToMatrix(mesh, coordinates);

    /*
     * Perform some iterations.
     */
    for (unsigned int i = 0; i < iterations; ++i) {
        coordinates += laplacian * coordinates;
    }

    /*
     * Reject nonfinite components before the low-level position setter can
     * substitute a zero point. Narrowing overflow is caught by the final audit.
     */
    if (!coordinates.allFinite()) {
        return false;
    }
    MatrixToCoordinates(coordinates, mesh);
    return true;
}

}

/**
 * @brief Protects both the input traversal and the final publication against degeneracy.
 * @param mesh Live version whose property handles must remain valid.
 * @param iterations Number of half-steps, with zero acting as a no-op.
 * @param useUniformLaplace Use uniform weights when enabled.
 * @return True if the mesh is valid and the edit was accepted.
 */
bool TryExplicitSmoothing(Mesh& mesh, unsigned int iterations, bool useUniformLaplace) {
    if (!mesh.IsManifoldSurface()) {
        return false;
    }
    if (!iterations || !mesh.VerticesCount()) {
        return true;
    }
    auto candidate = mesh.MakeSnapshot();
    return Smooth(*candidate, iterations, useUniformLaplace) && mesh.TryCommitPositions(*candidate);
}

/**
 * @brief Retains the original in-place interface for callers that ignore rejected edits.
 * @param mesh Live version, left intact when a candidate collapses.
 * @param iterations Number of half-steps.
 * @param useUniformLaplace Whether to weight neighbors uniformly.
 */
void ExplicitSmoothing(Mesh& mesh, unsigned int iterations, bool useUniformLaplace) {
    static_cast<void>(TryExplicitSmoothing(mesh, iterations, useUniformLaplace));
}

/**
 * @brief Performs the implicit smoothing step for halfedge connectivity.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param timestep Timestep.
 * @param iterations Number of update passes.
 * @param useUniformLaplace Whether to use uniform Laplacian weights.
 * @param rescale Flag controlling rescale.
 */
void ImplicitSmoothing(
    Mesh&        mesh,
    Scalar       timestep,
    unsigned int iterations,
    bool         useUniformLaplace,
    bool         rescale) {
    if (!mesh.VerticesCount()) {
        return;
    }

    /*
     * Store center and area.
     */
    Point  centerBefore(0, 0, 0);
    Scalar areaBefore(0);
    if (rescale) {
        centerBefore = Centroid(mesh);
        areaBefore   = SurfaceArea(mesh);
    }

    /*
     * Build system matrix A (clamp negative cotan weights to zero).
     */
    SparseMatrix   laplacian;
    DiagonalMatrix massMatrix;
    if (useUniformLaplace) {
        UniformLaplaceMatrix(mesh, laplacian);
        UniformMassMatrix(mesh, massMatrix);
    } else {
        LaplaceMatrix(mesh, laplacian);
        MassMatrix(mesh, massMatrix);
    }
    SparseMatrix systemMatrix = SparseMatrix(massMatrix) - timestep * laplacian;
    DenseMatrix  coordinates, rightHandSide;

    for (unsigned int iter = 0; iter < iterations; ++iter) {
        if (!useUniformLaplace) {
            MassMatrix(mesh, massMatrix);
            systemMatrix = SparseMatrix(massMatrix) - timestep * laplacian;
        }

        /*
         * Build right-hand side B.
         */
        CoordinatesToMatrix(mesh, coordinates);
        rightHandSide = massMatrix * coordinates;

        /*
         * Solve system.
         */
        auto isConstrained = [&](unsigned int i) { return mesh.IsBoundary(Vertex(i)); };
        coordinates        = CholeskySolve(systemMatrix, rightHandSide, isConstrained, coordinates);
        MatrixToCoordinates(coordinates, mesh);

        if (rescale) {
            /*
             * Restore original surface area.
             */
            Scalar areaAfter = SurfaceArea(mesh);
            Scalar scale     = sqrt(areaBefore / areaAfter);
            for (auto v : mesh.Vertices()) {
                mesh.SetPosition(v, mesh.GetPosition(v) * scale);
            }

            /*
             * Restore original center.
             */
            Point centerAfter = Centroid(mesh);
            Point trans       = centerBefore - centerAfter;
            for (auto v : mesh.Vertices()) {
                mesh.SetPosition(v, mesh.GetPosition(v) + trans);
            }
        }
    }
}

}
