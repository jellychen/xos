/**
 * @file solidify.cc
 * @brief Builds front and back layers from a fixed control version and joins each free rim.
 */

#include "solidify.h"

#include "op-substantialize-context.h"
#include "shell-charts.h"
#include "base/parallel/parallel.h"
#include "surface/algorithms/normals.h"
#include "surface/algorithms/subdivision-charts.h"
#include "surface/scoped-recycler.h"
#include "surface/topology-exception.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include <Eigen/Eigenvalues>

namespace XOS::TS::Surface::DeformationOps {

namespace {

/**
 * @brief Fits one unit of signed displacement against all incident supporting planes.
 * @param mesh Valid control mesh.
 * @param vertex Active corner of a single connected fan.
 * @param normals Cached unit face normals.
 * @param limit Maximum permitted displacement for one unit of thickness.
 * @return Minimum-norm least-squares direction, or zero on an unsafe fit.
 */
Point PlaneOffset(
    const Mesh&                mesh,
    Vertex                     vertex,
    const std::vector<Normal>& normals,
    double                     limit) {
    Eigen::Matrix3d system = Eigen::Matrix3d::Zero();
    Eigen::Vector3d rhs    = Eigen::Vector3d::Zero();
    for (auto f : mesh.Faces(vertex)) {
        const auto&           n = normals[f.Index()];
        const Eigen::Vector3d direction(n[0], n[1], n[2]);
        system.noalias() += direction * direction.transpose();
        rhs += direction;
    }

    /*
     * Flat fans leave two unconstrained directions and creases leave one.
     * Drop only the numerical null space so the sample does not drift tangentially.
     */
    const Eigen::SelfAdjointEigenSolver<Eigen::Matrix3d> solver(system);
    if (solver.info() != Eigen::Success) {
        return Point(0);
    }
    Eigen::Vector3d result = Eigen::Vector3d::Zero();
    const auto&     values = solver.eigenvalues();
    for (int i = 0; i < 3; ++i) {
        if (values[i] > values[2] * 1e-12) {
            const auto basis = solver.eigenvectors().col(i);
            result += basis * (basis.dot(rhs) / values[i]);
        }
    }
    if (!result.allFinite() || result.norm() > limit) {
        return Point(0);
    }
    for (auto f : mesh.Faces(vertex)) {
        const auto& n = normals[f.Index()];
        if (!(result.dot(Eigen::Vector3d(n[0], n[1], n[2])) > 0)) {
            return Point(0);
        }
    }
    return Point(result[0], result[1], result[2]);
}

/**
 * @brief Checks offset points before any low-level mesh setter can sanitize them.
 * @param p Displaced position.
 * @return False when any component is not a finite model coordinate.
 */
bool Finite(const Point& p) {
    return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]);
}

/**
 * @brief Appends each reversed polygon and aligns its attributes by destination vertex.
 * @param source Immutable original cycles.
 * @param child Unpublished surface with both sets of positions.
 * @param map Vertex partners and output face correspondence.
 * @throws TopologyException When a polygon cannot be connected to the existing patch.
 */
void BackFaces(const Mesh& source, Mesh& child, SolidifyMap& map) {
    std::vector<Vertex> loop;
    map.back_faces_.resize(source.FacesSize());
    for (auto f : source.Faces()) {
        loop.clear();
        for (auto v : source.Vertices(f)) {
            loop.push_back(map.back_vertices_[v.Index()]);
        }
        std::reverse(loop.begin(), loop.end());
        const auto back            = child.AddFace(loop);
        map.back_faces_[f.Index()] = back;
        child.CopyFaceCustomProperties(f, back);

        /*
         * The first incoming side on the back ends at the final original corner.
         * Its edge is the reverse of the original representative.
         */
        auto h = source.GetHalfedge(f);
        for (auto copy : child.Halfedges(back)) {
            child.CopyEdgeCustomProperties(source.GetEdge(h), child.GetEdge(copy));
            h = source.PrevHalfedge(h);
            child.CopyHalfedgeCustomProperties(h, copy);
        }
    }
}

/**
 * @brief Walks immutable source cycles so new edges cannot change the stopping condition.
 * @param source Original rim connectivity.
 * @param child Working version containing two oppositely wound surfaces.
 * @param map Matched vertices and newly created wall selections.
 * @throws TopologyException When any cross edge would be nonmanifold.
 */
void JoinRims(const Mesh& source, Mesh& child, SolidifyMap& map) {
    std::vector<bool>   used(source.HalfedgesSize());
    std::vector<Vertex> quad(4);
    for (auto start : source.Halfedges()) {
        if (!source.IsBoundary(start) || used[start.Index()]) {
            continue;
        }
        auto h = start;
        do {
            used[h.Index()] = true;
            quad[0]         = source.FromVertex(h);
            quad[1]         = source.ToVertex(h);
            quad[2]         = map.back_vertices_[quad[1].Index()];
            quad[3]         = map.back_vertices_[quad[0].Index()];
            const auto wall = child.AddFace(quad);
            map.walls_.emplace_back(h, wall);
            const auto a = source.OppositeHalfedge(h);
            const auto b = source.PrevHalfedge(a);
            child.CopyFaceCustomProperties(source.GetFace(a), wall);
            auto corner = child.GetHalfedge(wall);
            for (auto original : {a, b, b, a}) {
                child.CopyHalfedgeCustomProperties(original, corner);
                corner = child.NextHalfedge(corner);
            }
            h = source.NextHalfedge(h);
        } while (h != start);
    }
}

}

/**
 * @brief Evaluates every normal on the parent, then assembles and verifies a private solid.
 * @param source Immutable control mesh.
 * @param mapping Private handle correspondence for this evaluation.
 * @param session Optional legacy drag records, adopted only on success.
 * @return Accepted shell or null on invalid parameters, geometry or topology.
 */
std::shared_ptr<Mesh>
Solidify::Build(const Mesh& source, SolidifyMap& mapping, OPSubstantializeContext* session) const {
    if (!(front_ >= 0 && back_ >= 0 && (front_ > 0 || back_ > 0)) || !std::isfinite(front_) ||
        !std::isfinite(back_) || !std::isfinite(max_miter_) || max_miter_ < 1 ||
        !source.FacesCount() ||
        (source.HasVertexProperty("v:normal") && !source.GetVertexProperty<Normal>("v:normal")) ||
        (source.HasFaceProperty("f:normal") && !source.GetFaceProperty<Normal>("f:normal"))) {
        return {};
    }
    if (!source.FacesCount() || !Surface::Detail::SubdivisionCharts(source).Valid(source)) {
        return {};
    }
    size_t rim = 0;
    for (auto h : source.Halfedges()) {
        rim += source.IsBoundary(h);
    }
    constexpr size_t kLimit = std::min<uintmax_t>(kMaxIndex, SIZE_MAX) - 1;
    if (source.VerticesSize() > kLimit / 2 || rim > kLimit / 2 ||
        source.EdgesSize() > (kLimit / 2 - rim) / 2 || source.FacesSize() > (kLimit - rim) / 2) {
        return {};
    }

    /*
     * Preallocate once. Deleted slots stay buried so all original handles remain valid.
     * Only independent read-only stencil evaluations run on the worker pool.
     */
    const Surface::Detail::ScopedRecycler scope;
    auto                                  child = source.MakeSnapshot();
    child->reserve(
        source.VerticesSize() + source.VerticesCount(),
        source.EdgesSize() + source.EdgesCount() + rim,
        source.FacesSize() + source.FacesCount() + rim);
    mapping.back_vertices_.resize(source.VerticesSize());
    mapping.walls_.reserve(rim);
    {
        std::vector<Point>  directions(source.VerticesSize());
        std::vector<Normal> normals;
        if (session) {
            session->front_vertices_.reserve(source.VerticesCount());
            session->back_vertices_.reserve(source.VerticesCount());
        }

        /*
         * Reuse polygon normals across fans. Triangle corners retain the original
         * local cross product and its exact rounding in the compatibility mode.
         */
        normals.resize(source.FacesSize());
        Base::ParallelFor(normals.size(), 1024, [&](size_t i) {
            const Face face(i);
            if (!source.Available(face)) {
                return;
            }
            if (even_thickness_) {
                normals[i] = LocalFaceNormal(source, face);
            } else {
                const auto h = source.GetHalfedge(face);
                if (source.NextHalfedge(source.NextHalfedge(h)) != source.PrevHalfedge(h)) {
                    const auto n = FaceNormal(source, face);
                    normals[i]   = Dot(n, n) > 0 ? n : LocalFaceNormal(source, face);
                }
            }
        });
        Base::ParallelFor(directions.size(), 1024, [&](size_t i) {
            const Vertex vertex(i);
            if (source.Available(vertex)) {
                directions[i] = even_thickness_ ? PlaneOffset(source, vertex, normals, max_miter_)
                                                : VertexNormalWithCache(source, vertex, normals);
            }
        });
        for (auto v : source.Vertices()) {
            const auto& n     = directions[v.Index()];
            const auto& p     = source.GetPosition(v);
            const auto  front = p + front_ * n, back = p - back_ * n;
            if (!Finite(front) || !Finite(back) || !(Dot(n, n) > 0)) {
                return {};
            }
            if (front_ > 0) {
                child->SetPosition(v, front);
            }
            const auto copy = child->AddVertex(back);
            child->CopyVertexCustomProperties(v, copy);
            mapping.back_vertices_[v.Index()] = copy;
            if (session) {
                const glm::vec<3, Scalar> position(p[0], p[1], p[2]), direction(n[0], n[1], n[2]);
                session->front_vertices_.push_back({v, position, direction});
                session->back_vertices_.push_back({copy, position, -direction});
            }
        }
    }
    try {
        BackFaces(source, *child, mapping);
        if (rim) {
            JoinRims(source, *child, mapping);
        }
    } catch (const TopologyException&) {
        return {};
    }
    if (mapping.walls_.size() != rim || child->EdgesCount() != 2 * source.EdgesCount() + rim ||
        child->FacesCount() != 2 * source.FacesCount() + rim || !RefreshEditNormals(*child) ||
        !Detail::ChartWalls(source, *child, mapping)) {
        return {};
    }
    return child;
}

/**
 * @brief Builds a disconnected preview without changing the parent.
 * @param source Immutable control surface.
 * @param mapping Optional output correspondence.
 * @return Verified shell or null.
 */
std::shared_ptr<Mesh> Solidify::Preview(const Mesh& source, SolidifyMap* mapping) const {
    SolidifyMap map;
    auto        result = Build(source, map, nullptr);
    if (result && mapping) {
        *mapping = std::move(map);
    }
    return result;
}

/**
 * @brief Publishes the shell and its optional selections in a single transaction.
 * @param mesh Active mesh replaced only on success.
 * @param mapping Optional handle map, preserved on failure.
 * @return True for a complete solid.
 */
bool Solidify::Apply(Mesh& mesh, SolidifyMap* mapping) const {
    SolidifyMap map;
    const auto  result = Build(mesh, map, nullptr);
    if (!result) {
        return false;
    }
    mesh = *result;
    if (mapping) {
        *mapping = std::move(map);
    }
    return true;
}

/**
 * @brief Replaces a modifier stage with an inspected shell.
 * @param work Isolated stage from the modifier stack.
 * @return False without changes when evaluation fails.
 */
bool Solidify::operator()(std::shared_ptr<Mesh>& work) const {
    if (!work) {
        return false;
    }
    auto result = Preview(*work);
    if (!result) {
        return false;
    }
    work = std::move(result);
    return true;
}

}
