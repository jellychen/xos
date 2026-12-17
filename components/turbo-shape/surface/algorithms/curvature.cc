/**
 * @file curvature.cc
 * @brief Curvature for halfedge mesh.
 */

#include "curvature.h"

#include "normals.h"
#include "misc.h"
#include "laplace.h"

namespace XOS::TS::Surface {

/**
 * @brief Curvature analyzer for halfedge connectivity.
 */
class CurvatureAnalyzer {
public:

    /**
     * @brief Construct with mesh to be analyzed.
     * @param mesh Surface mesh whose connectivity and properties participate in the operation.
     */
    CurvatureAnalyzer(Mesh& mesh);

    /**
     * @brief Releases the resources held by this curvature analyzer.
     */
    ~CurvatureAnalyzer() {
        mesh_.RemoveVertexProperty(min_curvature_);
        mesh_.RemoveVertexProperty(max_curvature_);
    }

    /**
     * @brief Compute curvature information for each vertex, optionally followed by some smoothing
     * iterations of the curvature values.
     * @param postSmoothingSteps Post smoothing steps.
     */
    void Analyze(unsigned int postSmoothingSteps = 0);

    /**
     * @brief Compute curvature information for each vertex, optionally followed by some smoothing
     * iterations of the curvature values.
     * @param postSmoothingSteps Post smoothing steps.
     * @param twoRingNeighborhood Flag controlling two ring neighborhood.
     */
    void AnalyzeTensor(unsigned int postSmoothingSteps = 0, bool twoRingNeighborhood = false);

    /**
     * @brief Return mean curvature.
     * @param v Vertex handle in the active mesh.
     * @return Mean curvature.
     */
    Scalar MeanCurvature(Vertex v) const {
        return Scalar(0.5) * (min_curvature_[v] + max_curvature_[v]);
    }

    /**
     * @brief Return Gaussian curvature.
     * @param v Vertex handle in the active mesh.
     * @return Gauss curvature.
     */
    Scalar GaussCurvature(Vertex v) const {
        return min_curvature_[v] * max_curvature_[v];
    }

    /**
     * @brief Return minimum (signed) curvature.
     * @param v Vertex handle in the active mesh.
     * @return Min curvature.
     */
    Scalar MinCurvature(Vertex v) const {
        return min_curvature_[v];
    }

    /**
     * @brief Return maximum (signed) curvature.
     * @param v Vertex handle in the active mesh.
     * @return Max curvature.
     */
    Scalar MaxCurvature(Vertex v) const {
        return max_curvature_[v];
    }

    /**
     * @brief Return maximum absolute curvature.
     * @param v Vertex handle in the active mesh.
     * @return Max abs curvature.
     */
    Scalar MaxAbsCurvature(Vertex v) const {
        return std::max(fabs(min_curvature_[v]), fabs(max_curvature_[v]));
    }

private:

    /**
     * @brief Determine curvature values on boundary from non-boundary neighbors.
     */
    void SetBoundaryCurvatures();

    /**
     * @brief Smooth curvature values.
     * @param iterations Number of update passes.
     */
    void SmoothCurvatures(unsigned int iterations);

    /**
     * @brief Surface mesh used by the current operation.
     */
    Mesh& mesh_;

    /**
     * @brief Minimum curvature.
     */
    VertexProperty<Scalar> min_curvature_;

    /**
     * @brief Maximum curvature.
     */
    VertexProperty<Scalar> max_curvature_;
};

/**
 * @brief Initializes the curvature analyzer from the supplied parameters.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
CurvatureAnalyzer::CurvatureAnalyzer(Mesh& mesh) : mesh_(mesh) {
    min_curvature_ = mesh_.AddVertexProperty<Scalar>("curv:min");
    max_curvature_ = mesh_.AddVertexProperty<Scalar>("curv:max");
}

/**
 * @brief Evaluates local curvature over the selected vertex neighborhoods.
 * @param postSmoothingSteps Post smoothing steps.
 */
void CurvatureAnalyzer::Analyze(unsigned int postSmoothingSteps) {
    Scalar kmin, kmax, mean, gauss;
    Scalar area, sumAngles;
    Point  p0, p1, p2;

    /*
     * Compute area-normalized Laplace.
     */
    SparseMatrix laplacian;
    LaplaceMatrix(mesh_, laplacian);
    DiagonalMatrix massMatrix;
    MassMatrix(mesh_, massMatrix);
    DenseMatrix coordinates;
    CoordinatesToMatrix(mesh_, coordinates);
    DenseMatrix laplacianCoordinates = laplacian * coordinates;

    /*
     * Mean curvature as norm of Laplace Gauss curvatures as angle deficit min/max from mean/gauss.
     */
    for (auto v : mesh_.Vertices()) {
        kmin = kmax = 0.0;

        if (!mesh_.IsIsolated(v) && !mesh_.IsBoundary(v)) {
            p0 = mesh_.GetPosition(v);

            /*
             * Voronoi area.
             */
            area = massMatrix.diagonal()[v.Index()];

            /*
             * Angle sum.
             */
            sumAngles = 0.0;
            for (auto vh : mesh_.Halfedges(v)) {
                p1 = mesh_.GetPosition(mesh_.ToVertex(vh));
                p2 = mesh_.GetPosition(mesh_.ToVertex(mesh_.CcwRotatedHalfedge(vh)));
                sumAngles += Angle(p1 - p0, p2 - p0);
            }

            mean  = 0.5 * laplacianCoordinates.row(v.Index()).norm() / area;
            gauss = (2.0 * M_PI - sumAngles) / area;

            const Scalar s = sqrt(std::max(Scalar(0.0), mean * mean - gauss));
            kmin           = mean - s;
            kmax           = mean + s;
        }

        min_curvature_.Set(v, kmin);

        max_curvature_.Set(v, kmax);
    }

    /*
     * Boundary vertices: interpolate from interior neighbors.
     */
    SetBoundaryCurvatures();

    /*
     * Smooth curvatures values.
     */
    SmoothCurvatures(postSmoothingSteps);
}

/**
 * @brief Estimates principal curvature from the local curvature tensor.
 * @param postSmoothingSteps Post smoothing steps.
 * @param twoRingNeighborhood Flag controlling two ring neighborhood.
 */
void CurvatureAnalyzer::AnalyzeTensor(unsigned int postSmoothingSteps, bool twoRingNeighborhood) {
    auto area   = mesh_.AddVertexProperty<double>("curv:area", 0.0);
    auto normal = mesh_.AddFaceProperty<dvec3>("curv:normal");
    auto evec   = mesh_.AddEdgeProperty<dvec3>("curv:evec", dvec3(0, 0, 0));
    auto angle  = mesh_.AddEdgeProperty<double>("curv:angle", 0.0);

    dvec3  n0, n1, ev;
    double l, systemMatrix, beta, a1, a2, a3;
    dmat3  tensor;

    double eval1, eval2, eval3, kmin, kmax;
    dvec3  evec1, evec2, evec3;

    std::vector<Vertex> neighborhood;
    neighborhood.reserve(15);

    /*
     * Precompute Voronoi area per vertex.
     */
    DiagonalMatrix massMatrix;
    MassMatrix(mesh_, massMatrix);
    for (auto v : mesh_.Vertices()) {
        area.Set(v, massMatrix.diagonal()[v.Index()]);
    }

    /*
     * Precompute face normals.
     */
    for (auto f : mesh_.Faces()) {
        normal.Set(f, (dvec3)FaceNormal(mesh_, f));
    }

    /*
     * Precompute dihedralAngle*edge_length*edge per edge.
     */
    for (auto e : mesh_.Edges()) {
        auto h0 = mesh_.GetHalfedge(e, 0);
        auto h1 = mesh_.GetHalfedge(e, 1);
        auto f0 = mesh_.GetFace(h0);
        auto f1 = mesh_.GetFace(h1);
        if (f0.IsValid() && f1.IsValid()) {
            n0 = normal[f0];
            n1 = normal[f1];
            ev = (dvec3)mesh_.GetPosition(mesh_.ToVertex(h0));
            ev -= (dvec3)mesh_.GetPosition(mesh_.ToVertex(h1));
            l = Norm(ev);
            ev /= l;

            /*
             * Only consider half of the GetEdge (matching Voronoi area).
             */
            l *= 0.5;

            angle.Set(e, atan2(Dot(Cross(n0, n1), ev), Dot(n0, n1)));

            evec.Set(e, sqrt(l) * ev);
        }
    }

    /*
     * Compute curvature tensor for each vertex.
     */
    for (auto v : mesh_.Vertices()) {
        kmin = 0.0;
        kmax = 0.0;

        if (!mesh_.IsIsolated(v) && !mesh_.IsBoundary(v)) {
            /*
             * One-ring or two-ring neighborhood?
             */
            neighborhood.clear();
            neighborhood.push_back(v);
            if (twoRingNeighborhood) {
                for (auto vv : mesh_.Vertices(v)) {
                    neighborhood.push_back(vv);
                }
            }

            systemMatrix = 0.0;
            tensor       = dmat3(0.0);

            /*
             * Compute tensor over vertex neighborhood stored in vertices.
             */
            for (auto nit : neighborhood) {
                if (mesh_.IsBoundary(nit)) {
                    continue;
                }

                /*
                 * Accumulate tensor from dihedral angles around vertices.
                 */
                for (auto e : mesh_.Edges(nit)) {
                    ev   = evec[e];
                    beta = angle[e];
                    for (int i = 0; i < 3; ++i) {
                        for (int j = 0; j < 3; ++j) {
                            tensor(i, j) += beta * ev[i] * ev[j];
                        }
                    }
                }

                /*
                 * Accumulate area.
                 */
                systemMatrix += area[nit];
            }

            /*
             * Normalize tensor by accumulated.
             */
            tensor /= systemMatrix;

            /*
             * Eigen-decomposition.
             */
            bool ok = SymmetricEigendecomposition(tensor, eval1, eval2, eval3, evec1, evec2, evec3);
            if (ok) {
                /*
                 * Curvature values: normal vector -> eval with smallest absolute value evals are
                 * sorted in decreasing order.
                 */
                a1 = fabs(eval1);
                a2 = fabs(eval2);
                a3 = fabs(eval3);
                if (a1 < a2) {
                    if (a1 < a3) {
                        /*
                         * E1 is normal.
                         */
                        kmax = eval2;
                        kmin = eval3;
                    } else {
                        /*
                         * E3 is normal.
                         */
                        kmax = eval1;
                        kmin = eval2;
                    }
                } else {
                    if (a2 < a3) {
                        /*
                         * E2 is normal.
                         */
                        kmax = eval1;
                        kmin = eval3;
                    } else {
                        /*
                         * E3 is normal.
                         */
                        kmax = eval1;
                        kmin = eval2;
                    }
                }
            }
        }

        assert(kmin <= kmax);

        min_curvature_.Set(v, kmin);

        max_curvature_.Set(v, kmax);
    }

    /*
     * Clean-up properties.
     */
    mesh_.RemoveVertexProperty(area);
    mesh_.RemoveEdgeProperty(evec);
    mesh_.RemoveEdgeProperty(angle);
    mesh_.RemoveFaceProperty(normal);

    /*
     * Boundary vertices: interpolate from interior neighbors.
     */
    SetBoundaryCurvatures();

    /*
     * Smooth curvature values.
     */
    SmoothCurvatures(postSmoothingSteps);
}

/**
 * @brief Updates the boundary curvatures.
 */
void CurvatureAnalyzer::SetBoundaryCurvatures() {
    for (auto v : mesh_.Vertices()) {
        if (mesh_.IsBoundary(v)) {
            Scalar kmin(0.0), kmax(0.0), sum(0.0);
            for (auto vv : mesh_.Vertices(v)) {
                if (!mesh_.IsBoundary(vv)) {
                    sum += 1.0;
                    kmin += min_curvature_[vv];
                    kmax += max_curvature_[vv];
                }
            }

            if (sum) {
                kmin /= sum;
                kmax /= sum;
            }

            min_curvature_.Set(v, kmin);

            max_curvature_.Set(v, kmax);
        }
    }
}

/**
 * @brief Smooths the curvatures.
 * @param iterations Number of update passes.
 */
void CurvatureAnalyzer::SmoothCurvatures(unsigned int iterations) {
    /*
     * Laplace matrix (clamp negative cotan weights to zero).
     */
    SparseMatrix laplacian;
    LaplaceMatrix(mesh_, laplacian, true);

    /*
     * Normalize each row by sum of weights scale by 0.5 to make it more robust multiply by -1 to
     * make it neg. definite again.
     */
    DiagonalMatrix diagonal = laplacian.diagonal().asDiagonal().inverse();
    laplacian               = -0.5 * diagonal * laplacian;

    /*
     * Copy vertex curvatures to matrix.
     */
    const int   n = mesh_.VerticesCount();
    DenseMatrix curv(n, 2);
    for (auto v : mesh_.Vertices()) {
        curv(v.Index(), 0) = min_curvature_[v];
        curv(v.Index(), 1) = max_curvature_[v];
    }

    /*
     * Perform smoothing iterations.
     */
    for (unsigned int i = 0; i < iterations; ++i) {
        curv += laplacian * curv;
    }

    /*
     * Copy result to curvatures.
     */
    for (auto v : mesh_.Vertices()) {
        min_curvature_.Set(v, curv(v.Index(), 0));

        max_curvature_.Set(v, curv(v.Index(), 1));
    }
}

/**
 * @brief Maps vertex curvature to texture coordinates for visualization.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
void CurvatureToTextureCoordinates(Mesh& mesh) {
    auto curvatures = mesh.GetVertexProperty<Scalar>("v:curv");
    assert(curvatures);

    /*
     * Sort curvature values.
     */
    std::vector<Scalar> values;
    values.reserve(mesh.VerticesCount());
    for (auto v : mesh.Vertices()) {
        values.push_back(curvatures[v]);
    }
    std::sort(values.begin(), values.end());
    unsigned int n = values.size() - 1;

    /*
     * Clamp upper/lower 5%.
     */
    unsigned int i    = n / 20;
    Scalar       kmin = values[i];
    Scalar       kmax = values[n - 1 - i];

    /*
     * Generate 1D texture coordinates.
     */
    auto tex = mesh.EnsureVertexProperty<TexCoord>("v:tex");
    if (kmin < 0.0) {
        kmax = std::max(fabs(kmin), fabs(kmax));
        for (auto v : mesh.Vertices()) {
            tex.Set(v, TexCoord((0.5f * curvatures[v] / kmax) + 0.5f, 0.0));
        }
    } else {
        for (auto v : mesh.Vertices()) {
            tex.Set(v, TexCoord((curvatures[v] - kmin) / (kmax - kmin), 0.0));
        }
    }
}

/**
 * @brief Computes the curvature.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param c Curvature measure to compute at each vertex.
 * @param smoothingSteps Number of smoothing passes.
 * @param useTensor Whether to estimate the curvature tensor.
 * @param useTwoRing Whether to include the second ring of neighbors.
 * @throws InvalidInputException Unknown Curvature type.
 */
void ComputeCurvature(
    Mesh&     mesh,
    Curvature c,
    int       smoothingSteps,
    bool      useTensor,
    bool      useTwoRing) {
    CurvatureAnalyzer analyzer(mesh);
    if (useTensor) {
        analyzer.AnalyzeTensor(smoothingSteps, useTwoRing);
    } else {
        analyzer.Analyze(smoothingSteps);
    }

    auto curvatures = mesh.EnsureVertexProperty<Scalar>("v:curv");

    switch (c) {
    case Curvature::MIN: {
        for (auto v : mesh.Vertices()) {
            curvatures.Set(v, analyzer.MinCurvature(v));
        }
        break;
    }
    case Curvature::MAX: {
        for (auto v : mesh.Vertices()) {
            curvatures.Set(v, analyzer.MaxCurvature(v));
        }
        break;
    }
    case Curvature::MEAN: {
        for (auto v : mesh.Vertices()) {
            curvatures.Set(v, fabs(analyzer.MeanCurvature(v)));
        }
        break;
    }
    case Curvature::GAUSS: {
        for (auto v : mesh.Vertices()) {
            curvatures.Set(v, analyzer.GaussCurvature(v));
        }
        break;
    }
    case Curvature::MAX_ABS: {
        for (auto v : mesh.Vertices()) {
            curvatures.Set(v, analyzer.MaxAbsCurvature(v));
        }
        break;
    }
    default: throw InvalidInputException("Unknown Curvature type");
    }
}

}
