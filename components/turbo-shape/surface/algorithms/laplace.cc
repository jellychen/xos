/**
 * @file laplace.cc
 * @brief Laplace for halfedge mesh.
 */

#include "laplace.h"

#include "face-ring.h"
#include "misc.h"
#include "base/parallel/parallel.h"

#include <limits>
#include <stdexcept>

namespace XOS::TS::Surface {

namespace {

/**
 * @brief Compute triangle area (in double).
 * @param p0 First point.
 * @param p1 Second point.
 * @param p2 Third point.
 * @return Triarea.
 */
double Triarea(const Eigen::Vector3d& p0, const Eigen::Vector3d& p1, const Eigen::Vector3d& p2) {
    return 0.5 * (p1 - p0).cross(p2 - p0).norm();
}

/**
 * @brief Compute virtual vertex per polygon, represented by affine weights, such that the
 * resulting triangle fan minimizes the sum of squared triangle areas.
 * @param poly Poly.
 * @param weights Weights.
 */
void ComputeVirtualVertex(const DenseMatrix& poly, Eigen::VectorXd& weights) {
    const int n = poly.rows();

    /*
     * Setup array of positions and edges.
     */
    std::vector<dvec3> x(n), d(n);
    for (int i = 0; i < n; ++i) {
        x[i] = poly.row(i);
    }

    for (int i = 0; i < n; ++i) {
        d[i] = x[(i + 1) % n] - x[i];
    }

    /*
     * Setup matrix systemMatrix and rhs b see Equation (38) of "Polygon Laplacian made simple",
     * Eurographics 2020.
     */
    DenseMatrix     systemMatrix(n + 1, n);
    Eigen::VectorXd b(n + 1);
    for (int j = 0; j < n; ++j) {
        for (int i = j; i < n; ++i) {
            double coefficient(0.0), bi(0.0);
            for (int k = 0; k < n; ++k) {
                coefficient += Dot(Cross(x[j], d[k]), Cross(x[i], d[k]));
                bi += Dot(Cross(x[i], d[k]), Cross(x[k], d[k]));
            }
            systemMatrix(i, j) = systemMatrix(j, i) = coefficient;
            b(i)                                    = bi;
        }
    }

    for (int j = 0; j < n; ++j) {
        systemMatrix(n, j) = 1.0;
    }
    b(n) = 1.0;

    weights = systemMatrix.completeOrthogonalDecomposition().solve(b).topRows(n);
}

/**
 * @brief Assembles the triangular mass matrix.
 * @param p0 First point.
 * @param p1 Second point.
 * @param p2 Third point.
 * @param triangleMass Triangle mass.
 */
void TriangleMassMatrix(
    const Eigen::Vector3d& p0,
    const Eigen::Vector3d& p1,
    const Eigen::Vector3d& p2,
    DiagonalMatrix&        triangleMass) {
    /*
     * Three vertex positions.
     */
    const std::array<dvec3, 3> p = {p0, p1, p2};

    /*
     * Edge vectors.
     */
    std::array<dvec3, 3> e;
    for (int i = 0; i < 3; ++i) {
        e[i] = p[(i + 1) % 3] - p[i];
    }

    /*
     * Compute and Check (twice the) triangle area.
     */
    const auto triArea = Norm(Cross(e[0], e[1]));
    if (triArea <= std::numeric_limits<double>::min()) {
        triangleMass.setZero(3);
        return;
    }

    /*
     * Dot products for each corner (of its two emanating edge vectors).
     */
    std::array<double, 3> d;
    for (int i = 0; i < 3; ++i) {
        d[i] = -Dot(e[i], e[(i + 2) % 3]);
    }

    /*
     * Cotangents for each corner: cot = cos/sin = Dot(systemMatrix,B)/Norm(Cross(systemMatrix,B)).
     */
    std::array<double, 3> cot;
    for (int i = 0; i < 3; ++i) {
        cot[i] = d[i] / triArea;
    }

    /*
     * Compute area for each corner.
     */
    Eigen::Vector3d area;
    for (int i = 0; i < 3; ++i) {
        /*
         * Angle at corner is obtuse.
         */
        if (d[i] < 0.0) {
            area[i] = 0.25 * triArea;
        }

        /*
         * Angle at some other corner is obtuse.
         */
        else if (d[(i + 1) % 3] < 0.0 || d[(i + 2) % 3] < 0.0) {
            area[i] = 0.125 * triArea;
        }

        /*
         * No obtuse angles.
         */
        else {
            area[i] = 0.125 * (Sqrnorm(e[i]) * cot[(i + 2) % 3] +
                               Sqrnorm(e[(i + 2) % 3]) * cot[(i + 1) % 3]);
        }
    }

    triangleMass = area.asDiagonal();
}

/**
 * @brief Assembles the polygonal mass matrix.
 * @param polygon Polygon boundary.
 * @param polygonMass Polygon mass.
 */
void PolygonMassMatrix(const DenseMatrix& polygon, DiagonalMatrix& polygonMass) {
    const int n = (int)polygon.rows();

    /*
     * Shortcut for triangles.
     */
    if (n == 3) {
        TriangleMassMatrix(polygon.row(0), polygon.row(1), polygon.row(2), polygonMass);
        return;
    }

    /*
     * Compute position of virtual vertex.
     */
    Eigen::VectorXd vweights;
    ComputeVirtualVertex(polygon, vweights);
    Eigen::Vector3d vvertex = polygon.transpose() * vweights;

    /*
     * Laplace matrix of refined triangle fan.
     */
    DenseMatrix    fanMass = DenseMatrix::Zero(n + 1, n + 1);
    DiagonalMatrix triangleMass;
    for (int i = 0; i < n; ++i) {
        const int j = (i + 1) % n;

        /*
         * Build laplace matrix of one triangle.
         */
        TriangleMassMatrix(polygon.row(i), polygon.row(j), vvertex, triangleMass);

        /*
         * Assemble to laplace matrix for refined triangle fan (we are dealing with diagonal
         * matrices).
         */
        fanMass.diagonal()[i] += triangleMass.diagonal()[0];
        fanMass.diagonal()[j] += triangleMass.diagonal()[1];
        fanMass.diagonal()[n] += triangleMass.diagonal()[2];
    }

    /*
     * Build prolongation matrix.
     */
    DenseMatrix prolongation(n + 1, n);
    prolongation.setIdentity();
    prolongation.row(n) = vweights;

    /*
     * Build polygon laplace matrix by sandwiching.
     */
    DenseMatrix projectedMass = prolongation.transpose() * fanMass * prolongation;
    polygonMass               = projectedMass.rowwise().sum().asDiagonal();
}

/**
 * @brief Assembles the triangular laplace matrix.
 * @param p0 First point.
 * @param p1 Second point.
 * @param p2 Third point.
 * @param triangleLaplacian Triangle laplacian.
 */
void TriangleLaplaceMatrix(
    const Eigen::Vector3d& p0,
    const Eigen::Vector3d& p1,
    const Eigen::Vector3d& p2,
    DenseMatrix&           triangleLaplacian) {
    std::array<double, 3> l, l2, cot;

    /*
     * Squared edge lengths.
     */
    l2[0] = (p1 - p2).squaredNorm();
    l2[1] = (p0 - p2).squaredNorm();
    l2[2] = (p0 - p1).squaredNorm();

    /*
     * Edge lengths.
     */
    l[0] = sqrt(l2[0]);
    l[1] = sqrt(l2[1]);
    l[2] = sqrt(l2[2]);

    /*
     * Triangle area.
     */
    const double arg = (l[0] + (l[1] + l[2])) * (l[2] - (l[0] - l[1])) * (l[2] + (l[0] - l[1])) *
                       (l[0] + (l[1] - l[2]));
    const double area = 0.5 * sqrt(arg);

    if (area > std::numeric_limits<double>::min()) {
        /*
         * Cotangents of angles.
         */
        cot[0] = 0.25 * (l2[1] + l2[2] - l2[0]) / area;
        cot[1] = 0.25 * (l2[2] + l2[0] - l2[1]) / area;
        cot[2] = 0.25 * (l2[0] + l2[1] - l2[2]) / area;

        triangleLaplacian(0, 0) = cot[1] + cot[2];
        triangleLaplacian(1, 1) = cot[0] + cot[2];
        triangleLaplacian(2, 2) = cot[0] + cot[1];
        triangleLaplacian(1, 0) = triangleLaplacian(0, 1) = -cot[2];
        triangleLaplacian(2, 0) = triangleLaplacian(0, 2) = -cot[1];
        triangleLaplacian(2, 1) = triangleLaplacian(1, 2) = -cot[0];
    } else {
        /*
         * The temporary can be reused by consecutive triangles in a fan.
         * A collinear triangle must contribute no entries from its predecessor.
         */
        triangleLaplacian.setZero();
    }
}

/**
 * @brief Assembles the polygonal laplace matrix.
 * @param polygon Polygon boundary.
 * @param polygonLaplacian Polygon laplacian.
 */
void PolygonLaplaceMatrix(const DenseMatrix& polygon, DenseMatrix& polygonLaplacian) {
    const int n      = (int)polygon.rows();
    polygonLaplacian = DenseMatrix::Zero(n, n);

    /*
     * Shortcut for triangles.
     */
    if (n == 3) {
        TriangleLaplaceMatrix(polygon.row(0), polygon.row(1), polygon.row(2), polygonLaplacian);
        return;
    }

    /*
     * Compute position of virtual vertex.
     */
    Eigen::VectorXd vweights;
    ComputeVirtualVertex(polygon, vweights);
    Eigen::Vector3d vvertex = polygon.transpose() * vweights;

    /*
     * Laplace matrix of refined triangle fan.
     */
    DenseMatrix fanLaplacian = DenseMatrix::Zero(n + 1, n + 1);
    DenseMatrix triangleLaplacian(3, 3);
    for (int i = 0; i < n; ++i) {
        const int j = (i + 1) % n;

        /*
         * Build laplace matrix of one triangle.
         */
        TriangleLaplaceMatrix(polygon.row(i), polygon.row(j), vvertex, triangleLaplacian);

        /*
         * Assemble to laplace matrix for refined triangle fan.
         */
        fanLaplacian(i, i) += triangleLaplacian(0, 0);
        fanLaplacian(i, j) += triangleLaplacian(0, 1);
        fanLaplacian(i, n) += triangleLaplacian(0, 2);
        fanLaplacian(j, i) += triangleLaplacian(1, 0);
        fanLaplacian(j, j) += triangleLaplacian(1, 1);
        fanLaplacian(j, n) += triangleLaplacian(1, 2);
        fanLaplacian(n, i) += triangleLaplacian(2, 0);
        fanLaplacian(n, j) += triangleLaplacian(2, 1);
        fanLaplacian(n, n) += triangleLaplacian(2, 2);
    }

    /*
     * Build prolongation matrix.
     */
    DenseMatrix prolongation(n + 1, n);
    prolongation.setIdentity();
    prolongation.row(n) = vweights;

    /*
     * Build polygon laplace matrix by sandwiching.
     */
    polygonLaplacian = prolongation.transpose() * fanLaplacian * prolongation;
}

/**
 * @brief Assembles the triangular gradient matrix.
 * @param p0 First point.
 * @param p1 Second point.
 * @param p2 Third point.
 * @param gradientMatrix Gradient matrix.
 */
void TriangleGradientMatrix(
    const Eigen::Vector3d& p0,
    const Eigen::Vector3d& p1,
    const Eigen::Vector3d& p2,
    DenseMatrix&           gradientMatrix) {
    gradientMatrix.resize(3, 3);
    Eigen::Vector3d n = (p1 - p0).cross(p2 - p0);
    n /= n.squaredNorm();
    gradientMatrix.col(0) = n.cross(p2 - p1);
    gradientMatrix.col(1) = n.cross(p0 - p2);
    gradientMatrix.col(2) = n.cross(p1 - p0);
}

/**
 * @brief Assembles the polygonal gradient matrix.
 * @param polygon Polygon boundary.
 * @param polygonGradient Polygon gradient.
 */
void PolygonGradientMatrix(const DenseMatrix& polygon, DenseMatrix& polygonGradient) {
    const int n = (int)polygon.rows();

    /*
     * Compute position of virtual vertex.
     */
    Eigen::VectorXd vweights;
    ComputeVirtualVertex(polygon, vweights);
    Eigen::Vector3d vvertex = polygon.transpose() * vweights;

    DenseMatrix fanGradient = DenseMatrix::Zero(3 * n, n + 1);
    DenseMatrix Gtri(3, 3);
    int         row = 0;
    for (int i = 0; i < n; ++i) {
        const int j = (i + 1) % n;

        /*
         * Build laplace matrix of one triangle.
         */
        TriangleGradientMatrix(polygon.row(i), polygon.row(j), vvertex, Gtri);

        /*
         * Assemble to matrix for triangle fan.
         */
        for (int k = 0; k < 3; ++k) {
            fanGradient(row + k, i) += Gtri(k, 0);
            fanGradient(row + k, j) += Gtri(k, 1);
            fanGradient(row + k, n) += Gtri(k, 2);
        }

        row += 3;
    }

    /*
     * Build prolongation matrix.
     */
    DenseMatrix prolongation(n + 1, n);
    prolongation.setIdentity();
    prolongation.row(n) = vweights;

    /*
     * Build polygon gradient matrix by sandwiching (from left only).
     */
    polygonGradient = fanGradient * prolongation;
}

/**
 * @brief Performs the divmass matrix step for halfedge connectivity.
 * @param mesh Read-only surface mesh.
 * @param massMatrix Mass matrix.
 */
void DivmassMatrix(const Mesh& mesh, DiagonalMatrix& massMatrix) {
    /*
     * How many virtual triangles will we have after refinement?
     */
    unsigned int nt = 0;
    for (auto f : mesh.Faces()) {
        nt += mesh.Valence(f);
    }

    /*
     * Initialize global matrix.
     */
    massMatrix.resize(3 * nt);
    auto& diag = massMatrix.diagonal();

    /*
     * Polygon vertices.
     */
    std::vector<Vertex> vertices;

    /*
     * Positions of polygon vertices.
     */
    DenseMatrix polygon;

    unsigned int idx = 0;

    for (Face f : mesh.Faces()) {
        /*
         * Collect polygon vertices.
         */
        vertices.clear();
        for (Vertex v : mesh.Vertices(f)) {
            vertices.push_back(v);
        }
        const int n = vertices.size();

        polygon.resize(n, 3);
        for (int i = 0; i < n; ++i) {
            polygon.row(i) = (Eigen::Vector3d)mesh.GetPosition(vertices[i]);
        }

        /*
         * Compute position of virtual vertex.
         */
        Eigen::VectorXd vweights;
        ComputeVirtualVertex(polygon, vweights);
        Eigen::Vector3d vvertex = polygon.transpose() * vweights;

        for (int i = 0; i < n; ++i) {
            const double area = Triarea(polygon.row(i), polygon.row((i + 1) % n), vvertex);

            diag[idx++] = area;
            diag[idx++] = area;
            diag[idx++] = area;
        }
    }

    assert(idx == 3 * nt);
}

}

/**
 * @brief Assembles the uniform mass matrix.
 * @param mesh Read-only surface mesh.
 * @param massMatrix Mass matrix.
 */
void UniformMassMatrix(const Mesh& mesh, DiagonalMatrix& massMatrix) {
    const unsigned int n = mesh.VerticesCount();
    Eigen::VectorXd    diag(n);
    for (auto v : mesh.Vertices()) {
        diag[v.Index()] = mesh.Valence(v);
    }
    massMatrix = diag.asDiagonal();
}

/**
 * @brief Assembles the global mass matrix.
 * @param mesh Read-only surface mesh.
 * @param massMatrix Mass matrix.
 */
void MassMatrix(const Mesh& mesh, DiagonalMatrix& massMatrix) {
    const int nv = mesh.VerticesCount();

    /*
     * Polygon vertices.
     */
    std::vector<Vertex> vertices;

    /*
     * Positions of polygon vertices.
     */
    DenseMatrix polygon;

    /*
     * Local mass matrix.
     */
    DiagonalMatrix polygonMass;

    massMatrix.setZero(nv);

    for (Face f : mesh.Faces()) {
        /*
         * Collect polygon vertices.
         */
        vertices.clear();
        for (Vertex v : mesh.Vertices(f)) {
            vertices.push_back(v);
        }
        const int n = vertices.size();

        polygon.resize(n, 3);
        for (int i = 0; i < n; ++i) {
            polygon.row(i) = (Eigen::Vector3d)mesh.GetPosition(vertices[i]);
        }

        /*
         * Setup local mass matrix.
         */
        PolygonMassMatrix(polygon, polygonMass);

        /*
         * Assemble to global mass matrix.
         */
        for (int k = 0; k < n; ++k) {
            massMatrix.diagonal()[vertices[k].Index()] += polygonMass.diagonal()[k];
        }
    }
}

/**
 * @brief Assembles the uniform laplace matrix.
 * @param mesh Read-only surface mesh.
 * @param laplacian Laplacian.
 */
void UniformLaplaceMatrix(const Mesh& mesh, SparseMatrix& laplacian) {
    const unsigned int n = mesh.VerticesCount();

    std::vector<Triplet> triplets;

    /*
     * Conservative estimate for triangle meshes.
     */
    triplets.reserve(8 * n);

    for (auto vi : mesh.Vertices()) {
        const auto first  = mesh.GetHalfedge(vi);
        auto       side   = first;
        size_t     degree = 0;
        if (first.IsValid()) {
            do {
                if (!mesh.Available(side) || mesh.FromVertex(side) != vi ||
                    ++degree > mesh.HalfedgesSize()) {
                    throw std::invalid_argument("Invalid Laplace vertex fan");
                }
                const auto opposite = mesh.OppositeHalfedge(side);
                triplets.emplace_back(vi.Index(), mesh.ToVertex(side).Index(), 1.0);
                side = mesh.NextHalfedge(opposite);
            } while (side != first);
        }
        triplets.emplace_back(vi.Index(), vi.Index(), -static_cast<Scalar>(degree));
    }

    laplacian.resize(n, n);
    laplacian.setFromTriplets(triplets.begin(), triplets.end());
}

/**
 * @brief Assembles the global laplace matrix.
 * @param mesh Read-only surface mesh.
 * @param laplacian Laplacian.
 * @param clamp Flag controlling clamp.
 */
void LaplaceMatrix(const Mesh& mesh, SparseMatrix& laplacian, bool clamp) {
    /*
     * Each n-gon contributes n squared entries. Prefix sums assign disjoint
     * ranges without changing the face order of floating-point reductions.
     */
    constexpr size_t kLimit = std::numeric_limits<SparseMatrix::StorageIndex>::max();
    const size_t     nv     = mesh.VerticesCount();
    if (nv != mesh.VerticesSize() || nv > kLimit) {
        throw std::invalid_argument("Laplace assembly requires compact vertex indices");
    }
    const auto          slots = mesh.FacesSize();
    std::vector<size_t> offsets(slots + 1);
    Base::ParallelFor(slots, 2048, [&](size_t i) {
        const Face face(i);
        if (!mesh.IsDeleted(face)) {
            size_t n = 0;
            if (!Detail::VisitFaceRing(mesh, face, [&](Halfedge) {
                    ++n;
                    return true;
                })) {
                throw std::invalid_argument("Invalid Laplace face cycle");
            }
            if (n > kLimit / n) {
                throw std::length_error("Polygon exceeds sparse matrix capacity");
            }
            offsets[i + 1] = n * n;
        }
    });
    for (size_t i = 1; i <= slots; ++i) {
        offsets[i] += offsets[i - 1];
        if (offsets[i] > kLimit) {
            throw std::length_error("Laplace matrix exceeds sparse index capacity");
        }
    }

    /*
     * Reuse one local factorization workspace per batch. Only the receiving
     * triplet range is writable while workers read the current geometry.
     */
    constexpr size_t     kBatch = 256;
    std::vector<Triplet> triplets(offsets.back());
    Base::ParallelFor((slots + kBatch - 1) / kBatch, 2, [&](size_t batch) {
        std::vector<Vertex> vertices;
        DenseMatrix         polygon, local;
        const auto          end = std::min(slots, (batch + 1) * kBatch);
        for (size_t i = batch * kBatch; i < end; ++i) {
            if (offsets[i + 1] == offsets[i]) {
                continue;
            }
            vertices.clear();
            for (auto v : mesh.Vertices(Face(i))) {
                vertices.push_back(v);
            }
            const auto n = static_cast<int>(vertices.size());
            polygon.resize(n, 3);
            for (int j = 0; j < n; ++j) {
                polygon.row(j) = static_cast<Eigen::Vector3d>(mesh.GetPosition(vertices[j]));
            }
            PolygonLaplaceMatrix(polygon, local);
            auto out = offsets[i];
            for (int column = 0; column < n; ++column) {
                for (int row = 0; row < n; ++row) {
                    triplets[out++] = Triplet(
                        vertices[row].Index(), vertices[column].Index(), -local(row, column));
                }
            }
        }
    });

    laplacian.resize(nv, nv);
    laplacian.setFromTriplets(triplets.begin(), triplets.end());

    /*
     * Clamp negative off-diagonal entries to zero.
     */
    if (clamp) {
        for (unsigned int k = 0; k < laplacian.outerSize(); k++) {
            double diagOffset(0.0);

            for (SparseMatrix::InnerIterator iter(laplacian, k); iter; ++iter) {
                if (iter.row() != iter.col() && iter.value() < 0.0) {
                    diagOffset += -iter.value();
                    iter.valueRef() = 0.0;
                }
            }

            for (SparseMatrix::InnerIterator iter(laplacian, k); iter; ++iter) {
                if (iter.row() == iter.col() && iter.value() < 0.0) {
                    iter.valueRef() -= diagOffset;
                }
            }
        }
    }
}

/**
 * @brief Assembles the global gradient matrix.
 * @param mesh Read-only surface mesh.
 * @param gradientMatrix Gradient matrix.
 */
void GradientMatrix(const Mesh& mesh, SparseMatrix& gradientMatrix) {
    const int nv = mesh.VerticesCount();

    /*
     * How many virtual triangles will we have after refinement? triangles are not refined, other
     * polygons are.
     */
    unsigned int nt = 0;
    for (auto f : mesh.Faces()) {
        nt += mesh.Valence(f);
    }

    /*
     * Polygon vertices.
     */
    std::vector<Vertex> vertices;

    /*
     * Positions of polygon vertices.
     */
    DenseMatrix polygon;

    /*
     * Local gradient matrix.
     */
    DenseMatrix polygonGradient;

    std::vector<Triplet> triplets;
    triplets.reserve(9 * nt);

    unsigned int nRows = 0;

    for (Face f : mesh.Faces()) {
        /*
         * Collect polygon vertices.
         */
        vertices.clear();
        for (Vertex v : mesh.Vertices(f)) {
            vertices.push_back(v);
        }
        const int n = vertices.size();

        polygon.resize(n, 3);
        for (int i = 0; i < n; ++i) {
            polygon.row(i) = (Eigen::Vector3d)mesh.GetPosition(vertices[i]);
        }

        /*
         * Setup local element matrix.
         */
        PolygonGradientMatrix(polygon, polygonGradient);

        /*
         * Assemble to global matrix.
         */
        for (int j = 0; j < polygonGradient.cols(); ++j) {
            for (int i = 0; i < polygonGradient.rows(); ++i) {
                triplets.emplace_back(nRows + i, vertices[j].Index(), polygonGradient(i, j));
            }
        }

        nRows += polygonGradient.rows();
    }
    assert(nRows == 3 * nt);

    /*
     * Build sparse matrix from triplets.
     */
    gradientMatrix.resize(nRows, nv);
    gradientMatrix.setFromTriplets(triplets.begin(), triplets.end());
}

/**
 * @brief Assembles the global divergence matrix.
 * @param mesh Read-only surface mesh.
 * @param diagonal Diagonal.
 */
void DivergenceMatrix(const Mesh& mesh, SparseMatrix& diagonal) {
    SparseMatrix gradientMatrix;
    GradientMatrix(mesh, gradientMatrix);
    DiagonalMatrix massMatrix;
    DivmassMatrix(mesh, massMatrix);
    diagonal = -gradientMatrix.transpose() * massMatrix;
}

/**
 * @brief Stores vertex coordinates in dense matrix rows.
 * @param mesh Read-only surface mesh.
 * @param coordinates Coordinates.
 */
void CoordinatesToMatrix(const Mesh& mesh, DenseMatrix& coordinates) {
    coordinates.resize(mesh.VerticesCount(), 3);
    for (auto v : mesh.Vertices()) {
        coordinates.row(v.Index()) = static_cast<Eigen::Vector3d>(mesh.GetPosition(v));
    }
}

/**
 * @brief Updates mesh positions from the rows of the coordinate matrix.
 * @param coordinates Coordinates.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
void MatrixToCoordinates(const DenseMatrix& coordinates, Mesh& mesh) {
    assert((size_t)coordinates.rows() == mesh.VerticesCount() && coordinates.cols() == 3);
    for (auto v : mesh.Vertices()) {
        mesh.SetPosition(v, coordinates.row(v.Index()));
    }
}

}
