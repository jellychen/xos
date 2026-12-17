/**
 * @file parameterization.cc
 * @brief Parameterization for halfedge mesh.
 */

#include "parameterization.h"

#include "laplace.h"
#include "triangularization.h"

#include <cmath>
#include <cstdint>
#include <vector>

namespace XOS::TS::Surface {

namespace {

/**
 * @brief Checks for boundary.
 * @param mesh Read-only surface mesh.
 * @return True if boundary is available.
 */
bool HasBoundary(const Mesh& mesh) {
    for (auto v : mesh.Vertices()) {
        if (mesh.IsBoundary(v)) {
            return true;
        }
    }

    return false;
}

/**
 * @brief Pins two distant boundary vertices to remove translation and rotation freedom.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param locked Scratch flags indexed by physical vertex slot.
 * @throws InvalidInputException When the boundary has no two distinct positions.
 */
void SetupLscmBoundary(Mesh& mesh, std::vector<uint8_t>& locked) {
    /*
     * Constrain the two boundary vertices farthest from each other to fix the translation and
     * rotation of the resulting parameterization.
     */

    /*
     * Vertex properties.
     */
    auto pos = mesh.EnsureVertexProperty<Point>("v:point");
    auto tex = mesh.EnsureVertexProperty<TexCoord>("v:tex");

    /*
     * Find boundary vertices and store handles in vector.
     */
    std::vector<Vertex> boundary;
    for (auto v : mesh.Vertices()) {
        if (mesh.IsBoundary(v)) {
            boundary.push_back(v);
        }
    }

    /*
     * Find boundary vertices with largest distance.
     */
    Scalar diameter = 0;
    Vertex v1, v2;
    for (size_t i = 0; i < boundary.size(); ++i) {
        for (size_t j = i + 1; j < boundary.size(); ++j) {
            const Scalar distance = Distance(pos[boundary[i]], pos[boundary[j]]);
            if (distance > diameter) {
                diameter = distance;
                v1       = boundary[i];
                v2       = boundary[j];
            }
        }
    }
    if (!v1.IsValid() || !v2.IsValid()) {
        throw InvalidInputException("LSCM needs two distinct boundary vertices");
    }

    /*
     * Pin these two boundary vertices.
     */
    for (auto v : mesh.Vertices()) {
        tex(v, true) = TexCoord(0.5, 0.5);
    }

    tex(v1, true) = TexCoord(0.0, 0.0);

    tex(v2, true) = TexCoord(1.0, 1.0);

    locked[v1.Index()] = 1;
    locked[v2.Index()] = 1;
}

/**
 * @brief Solves the least-squares conformal equations on a private triangular mesh.
 * @param mesh Working version with two distinct boundary anchors.
 * @throws InvalidInputException When a triangle collapses or boundary anchors coincide.
 * @throws SolverException When the constrained Laplacian is singular.
 */
void SolveChart(Mesh& mesh) {
    /*
     * Keep scratch arrays outside the property namespace. A model may already
     * own attributes with the names used by older versions of this solver.
     */
    std::vector<uint8_t> locked(mesh.VerticesSize());
    std::vector<int>     idx(mesh.VerticesSize(), -1);
    std::vector<dvec2>   weight(mesh.HalfedgesSize());
    SetupLscmBoundary(mesh, locked);
    const auto pos = mesh.GetVertexProperty<Point>("v:point");
    auto       tex = mesh.GetVertexProperty<TexCoord>("v:tex");

    /*
     * Compute weights/gradients per face/halfedge.
     */
    for (auto f : mesh.Faces()) {
        /*
         * Collect face halfedge.
         */
        auto fhIt = mesh.Halfedges(f);
        auto ha   = *fhIt;
        ++fhIt;
        auto hb = *fhIt;
        ++fhIt;
        auto hc = *fhIt;

        /*
         * Collect face vertices.
         */
        auto a = (dvec3)pos[mesh.ToVertex(ha)];
        auto b = (dvec3)pos[mesh.ToVertex(hb)];
        auto c = (dvec3)pos[mesh.ToVertex(hc)];

        /*
         * Calculate local coordinate system.
         */
        dvec3 z = Normalize(Cross(Normalize(c - b), Normalize(a - b)));
        dvec3 x = Normalize(b - a);
        dvec3 y = Normalize(Cross(z, x));

        /*
         * Calculate local vertex coordinates.
         */
        dvec2 a2d(0.0, 0.0);
        dvec2 b2d(Norm(b - a), 0.0);
        dvec2 c2d(Dot(c - a, x), Dot(c - a, y));

        /*
         * Calculate double triangle area.
         */
        z           = Cross(c - b, a - b);
        double area = Norm(z);
        if (!(area > 0) || !std::isfinite(area)) {
            throw InvalidInputException("LSCM needs nondegenerate triangles");
        }
        area = 1.0 / area;

        /*
         * Calculate W_j,Ti (index by corner a,b,c and real/imaginary).
         */
        double wAr = c2d[0] - b2d[0];
        double wBr = a2d[0] - c2d[0];
        double wCr = b2d[0] - a2d[0];
        double wAi = c2d[1] - b2d[1];
        double wBi = a2d[1] - c2d[1];
        double wCi = b2d[1] - a2d[1];

        /*
         * Store matrix information per halfedge.
         */
        weight[ha.Index()] = dvec2(wAr * area, wAi * area);

        weight[hb.Index()] = dvec2(wBr * area, wBi * area);

        weight[hc.Index()] = dvec2(wCr * area, wCi * area);
    }

    /*
     * Collect free (non-boundary) vertices in array freeVertices[] assign indices such that idx[
     * freeVertices[j] ] == j.
     */
    unsigned int        j = 0;
    std::vector<Vertex> freeVertices;
    freeVertices.reserve(mesh.VerticesCount());
    for (auto v : mesh.Vertices()) {
        if (!locked[v.Index()]) {
            idx[v.Index()] = j++;

            freeVertices.push_back(v);
        }
    }

    /*
     * Build matrix and rhs.
     */
    const size_t       nv  = mesh.VerticesSize();
    const size_t       nv2 = 2 * nv;
    const unsigned int n   = freeVertices.size();
    Vertex             vi, vj;
    Halfedge           hh;
    double             si, sj0, sj1, sign;
    int                row(0), c0, c1;

    Eigen::SparseMatrix<double>         A(2 * n, 2 * n);
    Eigen::VectorXd                     b = Eigen::VectorXd::Zero(2 * n);
    std::vector<Eigen::Triplet<double>> triplets;

    for (unsigned int i = 0; i < nv2; ++i) {
        vi = Vertex(i % nv);
        if (mesh.IsDeleted(vi)) {
            continue;
        }

        if (i < nv) {
            sign = 1.0;
            c0   = 0;
            c1   = 1;
        } else {
            sign = -1.0;
            c0   = 1;
            c1   = 0;
        }

        if (!locked[vi.Index()]) {
            si = 0;

            for (auto h : mesh.Halfedges(vi)) {
                vj  = mesh.ToVertex(h);
                sj0 = sj1 = 0;

                if (!mesh.IsBoundary(h)) {
                    const dvec2& wj = weight[h.Index()];
                    const dvec2& wi = weight[mesh.PrevHalfedge(h).Index()];

                    sj0 += sign * wi[c0] * wj[0] + wi[c1] * wj[1];
                    sj1 += -sign * wi[c0] * wj[1] + wi[c1] * wj[0];
                    si += wi[0] * wi[0] + wi[1] * wi[1];
                }

                h = mesh.OppositeHalfedge(h);
                if (!mesh.IsBoundary(h)) {
                    const dvec2& wi = weight[h.Index()];
                    const dvec2& wj = weight[mesh.PrevHalfedge(h).Index()];

                    sj0 += sign * wi[c0] * wj[0] + wi[c1] * wj[1];
                    sj1 += -sign * wi[c0] * wj[1] + wi[c1] * wj[0];
                    si += wi[0] * wi[0] + wi[1] * wi[1];
                }

                if (!locked[vj.Index()]) {
                    triplets.emplace_back(row, idx[vj.Index()], sj0);
                    triplets.emplace_back(row, idx[vj.Index()] + n, sj1);
                } else {
                    b[row] -= sj0 * tex[vj][0];
                    b[row] -= sj1 * tex[vj][1];
                }
            }

            triplets.emplace_back(row, idx[vi.Index()] + (i < nv ? 0 : n), 0.5 * si);

            ++row;
        }
    }

    /*
     * Build sparse matrix from triplets.
     */
    A.setFromTriplets(triplets.begin(), triplets.end());

    /*
     * Solve A*X = B.
     */
    Eigen::SimplicialLDLT<Eigen::SparseMatrix<double>> solver(A);
    if (solver.info() != Eigen::Success) {
        throw SolverException("LSCM factorization failed");
    }
    const Eigen::VectorXd x = solver.solve(b);
    if (solver.info() != Eigen::Success || !x.allFinite()) {
        throw SolverException("LSCM did not produce a finite solution");
    } else {
        /*
         * Copy solution.
         */
        for (unsigned int i = 0; i < n; ++i) {
            tex(freeVertices[i], true) = TexCoord(x[i], x[i + n]);
        }
    }

    /*
     * Scale tex coordinates to unit square.
     */
    TexCoord bbmin(1, 1), bbmax(0, 0);
    for (auto v : mesh.Vertices()) {
        bbmin = Min(bbmin, tex[v]);
        bbmax = Max(bbmax, tex[v]);
    }
    bbmax -= bbmin;
    Scalar s = std::max(bbmax[0], bbmax[1]);
    for (auto v : mesh.Vertices()) {
        auto texData = tex[v];
        texData -= bbmin;
        texData /= s;
        tex(v, true) = texData;
    }
}

}

/**
 * @brief Computes UVs on a triangulated working version while preserving the original polygons.
 * @param mesh Receives vertex texture coordinates only after the solve succeeds.
 * @param mustHasBoundary True when the caller has already checked for a boundary.
 * @throws InvalidInputException If no distinct boundary anchors can be chosen.
 * @throws SolverException When the conformal system cannot be solved.
 */
void LscmParameterization(Mesh& mesh, bool mustHasBoundary) {
    if (!mustHasBoundary && !HasBoundary(mesh)) {
        throw InvalidInputException("LSCM needs an open surface");
    }

    auto working = mesh.MakeSnapshot();
    if (!working->IsTriangleMesh()) {
        Triangulate(*working);
    }
    SolveChart(*working);

    const auto uv     = working->GetVertexProperty<TexCoord>("v:tex");
    auto       result = mesh.EnsureVertexProperty<TexCoord>("v:tex");
    for (const auto vertex : mesh.Vertices()) {
        result.Set(vertex, uv[vertex]);
    }
}

}
