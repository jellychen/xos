/**
 * @file path-mesh.cc
 * @brief Tessellates path sweeps with one parameter grid per section and trajectory span.
 * @details Uses the native SMLib tensor evaluation and control hull bounds. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "swept-sheet.h"
#include "wall-sampling.h"
#include "wall-seam.h"
#include "solid/runtime/work-scope.h"
#include "solid/tessellation/grid.h"
#include "solid/surface/tensor-evaluator.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Index                         = std::uint32_t;
using Point                         = glm::dvec3;
using Grid                          = std::vector<double>;
constexpr std::size_t kVertexBudget = 2 * Detail::kStationLimit;

/**
 * @brief Discards a partial render and reports the reason.
 * @param status Failure category.
 * @return Empty buffers.
 */
RenderMesh MeshFailure(MeshStatus status) {
    RenderMesh mesh;
    mesh.status_ = status;
    return mesh;
}

/**
 * @brief Collects chord bounds for the initial curve in each direction.
 * @param net One wall, retaining both native parameter domains.
 * @param axis Variable chart parameter.
 * @param tolerance Chord tolerance before applying station stretch.
 * @param scratch Reusable storage for a V column.
 * @param grid Shared samples, filled only at the first encounter.
 * @param error Running maximum hull distance.
 * @return True on a complete grid.
 */
bool SampleSpan(
    const Tensor&            net,
    unsigned                 axis,
    double                   tolerance,
    std::vector<glm::dvec4>& scratch,
    Grid&                    grid,
    double&                  error) {
    if (!grid.empty()) {
        return true;
    }
    const auto width = net.basis_[0].Count();
    if (axis == 0) {
        return Detail::WallStations(
            net.basis_[0], std::span(net.controls_).first(width), tolerance, grid, error);
    }
    scratch.clear();
    for (std::size_t i = 0; i < net.controls_.size(); i += width) {
        scratch.push_back(net.controls_[i]);
    }
    return Detail::WallStations(net.basis_[1], scratch, tolerance, grid, error);
}

/**
 * @brief Refines both parameters together, sharing the final stations of every incident edge.
 * @param faces Rectangular pieces of the same skin.
 * @param layout Row and column of each piece.
 * @param section Common V stations per column.
 * @param rail Common U stations per row.
 * @param origin Local packing origin.
 * @param budget Available sampling error.
 * @param error Receives the largest sampled deviation.
 * @return Completion status, with no partial buffers published.
 */
MeshStatus SampleLoft(
    std::span<const Surface>    faces,
    std::span<const glm::uvec2> layout,
    std::span<Grid>             section,
    std::span<Grid>             rail,
    Point                       origin,
    double                      budget,
    double&                     error) {
    TessellationOptions options;
    options.origin_    = origin;
    options.tolerance_ = budget;
    RenderMesh scratch;
    for (unsigned pass = 0; pass < 16; ++pass) {
        bool changed     = false;
        error            = 0.;
        std::size_t size = 0;
        for (Index f = 0; f < faces.size(); ++f) {
            if (WorkScope::Cancelled()) {
                return MeshStatus::CANCELLED;
            }
            auto&       u     = rail[layout[f].x];
            auto&       v     = section[layout[f].y];
            const auto& basis = faces[f].ControlNet()->basis_;
            const auto  seed  = [](Grid& stations, const Basis& space) {
                if (stations.empty()) {
                    std::ranges::unique_copy(space.Knots(), std::back_inserter(stations));
                }
            };
            seed(u, basis[0]);
            seed(v, basis[1]);
            const auto nu = u.size(), nv = v.size();
            if (nu > (kVertexBudget - size) / nv) {
                return MeshStatus::BUDGET;
            }
            Detail::Grid grid{
                {basis[0].Range(), basis[1].Range()},
                {          nu - 1,           nv - 1}
            };
            std::array<Grid, 2> stations{std::move(u), std::move(v)};
            const auto status = Detail::SamplePatch(faces[f], grid, options, scratch, &stations);
            if (status != MeshStatus::SUCCESS) {
                return status;
            }
            u = std::move(stations[0]);
            v = std::move(stations[1]);
            changed |= u.size() != nu || v.size() != nv;
            if (u.size() > (kVertexBudget - size) / v.size()) {
                return MeshStatus::BUDGET;
            }
            size += u.size() * v.size();
            error = std::max(error, scratch.deviation_);
        }
        if (!changed || faces.size() == 1) {
            return MeshStatus::SUCCESS;
        }
    }
    return MeshStatus::BUDGET;
}
}

/**
 * @brief Builds welded path walls without an intermediate derivative grid.
 * @param tolerance Combined position and chord budget in world units.
 * @return Oriented render attributes or empty buffers on failure.
 */
RenderMesh SweptSheet::MeshPath(double tolerance) const {
    if (WorkScope::Cancelled()) {
        return MeshFailure(MeshStatus::CANCELLED);
    }
    std::size_t spans = 0, columns = 0;
    for (const auto key : layout_) {
        spans   = std::max(spans, std::size_t(key.x) + 1);
        columns = std::max(columns, std::size_t(key.y) + 1);
    }
    const auto              bound  = std::min(limit_, tolerance);
    const auto              budget = .4 * (bound - residual_);
    std::vector<Grid>       section(columns), rail(spans);
    std::vector<glm::dvec4> scratch;
    double                  profileError = 0., railError = 0.;
    if (loft_) {
        const auto status =
            SampleLoft(faces_, layout_, section, rail, origin_, 2. * budget, railError);
        if (status != MeshStatus::SUCCESS) {
            return MeshFailure(status);
        }
    }
    std::size_t size = 0, triangles = 0;
    for (std::size_t f = 0; f < faces_.size(); ++f) {
        if (WorkScope::Cancelled()) {
            return MeshFailure(MeshStatus::CANCELLED);
        }
        const auto& net = *faces_[f].ControlNet();
        auto&       a   = section[layout_[f].y];
        auto&       b   = rail[layout_[f].x];
        if (!SampleSpan(net, path_in_u_, budget / stretch_, scratch, a, profileError) ||
            !SampleSpan(net, !path_in_u_, budget, scratch, b, railError) || a.size() < 2 ||
            b.size() < 2 || a.size() > (kVertexBudget - size) / b.size()) {
            return MeshFailure(MeshStatus::BUDGET);
        }
        size += a.size() * b.size();
        triangles += 2 * (a.size() - 1) * (b.size() - 1);
    }

    RenderMesh mesh;
    mesh.origin_ = origin_;
    mesh.positions_.reserve(size);
    mesh.normals_.reserve(size);
    mesh.uvs_.reserve(size);
    mesh.weld_.reserve(size);
    mesh.triangles_.reserve(triangles);
    mesh.triangle_faces_.reserve(triangles);
    std::vector<Index>            corners(points_.size(), UINT32_MAX);
    std::vector<Detail::WallSeam> seams(topology_.Edges().Ids().size());
    double                        packing = 0.;
    for (Index f = 0; f < faces_.size(); ++f) {
        if (WorkScope::Cancelled()) {
            return MeshFailure(MeshStatus::CANCELLED);
        }
        const auto&             a     = section[layout_[f].y];
        const auto&             b     = rail[layout_[f].x];
        const auto&             u     = path_in_u_ ? b : a;
        const auto&             v     = path_in_u_ ? a : b;
        const auto              width = Index(u.size()), height = Index(v.size());
        const auto&             loop  = std::get<0>(topology_.FaceLoops(f)->front());
        const auto              left  = *topology_.EdgeVertices(loop[0].first);
        const auto              right = *topology_.EdgeVertices(loop[2].first);
        const auto&             net   = *faces_[f].ControlNet();
        Detail::TensorEvaluator eval(net);
        for (Index j = 0; j < height; ++j) {
            const bool rim = !j || j + 1 == height;
            for (Index i = 0; i < width; ++i) {
                const auto id = Index(mesh.positions_.size());
                if (id % 1024 == 0 && WorkScope::Cancelled()) {
                    return MeshFailure(MeshStatus::CANCELLED);
                }
                const auto jet    = eval.Evaluate(u[i], v[j], false);
                const auto normal = jet ? jet->Normal() : std::nullopt;
                if (!normal) {
                    return MeshFailure(MeshStatus::SINGULAR);
                }
                auto       p      = jet->point_ - origin_;
                Index      leader = id;
                const bool side   = !i || i + 1 == width;
                if (side && rim) {
                    const auto vertex = (i ? right : left)[j != 0];
                    auto&      first  = corners[vertex];
                    if (first == UINT32_MAX) {
                        first = id;
                    }
                    leader = first;
                    p      = *VertexPoint(vertex) - origin_;
                } else if (side) {
                    leader = seams[loop[i ? 2 : 0].first].Weld(id, j - 1, width, height - 2);
                } else if (rim) {
                    leader = seams[loop[j ? 3 : 1].first].Weld(id, i - 1, 1, width - 2);
                }
                if (leader > id) {
                    return MeshFailure(MeshStatus::TOPOLOGY);
                }
                const auto position = leader == id ? glm::vec3(p) : mesh.positions_[leader];
                const auto gap      = glm::distance(Point(position), jet->point_ - origin_);
                if (!std::isfinite(gap)) {
                    return MeshFailure(MeshStatus::PRECISION);
                }
                packing = std::max(packing, gap);
                mesh.positions_.push_back(position);
                mesh.normals_.emplace_back(*normal);
                mesh.uvs_.emplace_back(
                    (u[i] - u.front()) / (u.back() - u.front()),
                    (v[j] - v.front()) / (v.back() - v.front()));
                mesh.weld_.push_back(leader);
                if (!i || !j) {
                    continue;
                }
                const Index start = id - width - 1;
                for (const auto tri :
                     {glm::uvec3(start, start + 1, id), glm::uvec3(start, id, id - 1)}) {
                    if (!Detail::WallTriangle(mesh, tri)) {
                        return MeshFailure(MeshStatus::TOPOLOGY);
                    }
                    mesh.triangles_.push_back(tri);
                    mesh.triangle_faces_.push_back(f);
                }
            }
        }
    }
    mesh.deviation_ = stretch_ * profileError + railError + packing;
    if (!(mesh.deviation_ <= bound)) {
        return MeshFailure(MeshStatus::PRECISION);
    }
    if (WorkScope::Cancelled()) {
        return MeshFailure(MeshStatus::CANCELLED);
    }
    mesh.status_ = MeshStatus::SUCCESS;
    return mesh;
}

}
