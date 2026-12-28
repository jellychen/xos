/**
 * @file revolved-mesh.cc
 * @brief Samples rational angular charts with shared meridian grids and singular pole fans.
 * @details Adapted from SMLib rational circle and tensor evaluation. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "revolved-sheet.h"
#include "wall-sampling.h"
#include "wall-seam.h"
#include "solid/runtime/work-scope.h"
#include "solid/surface/tensor-evaluator.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Point = glm::dvec3;
using Index = std::uint32_t;

/**
 * @brief Maximum number of attribute vertices in a single render request.
 */
constexpr std::size_t kVertexLimit = 2 * Detail::kStationLimit;

/**
 * @brief Computes the common subdivisions per rational circle span.
 * @param radians Angle of one span, bounded by the conic convention.
 * @param radius Greatest control-polygon radius.
 * @param budget Angular sagitta budget.
 * @param error Receives a bound on the angular chord height.
 * @return Number of intervals, or zero if the requested precision exceeds the mesh budget.
 */
unsigned AngularSteps(double radians, double radius, double budget, double& error) noexcept {
    /*
     * A quadratic circle's parameter is fastest at its span midpoint.
     * This derivative bound permits equal parameter steps with one shared
     * count at every radius, including conical and spherical pole fans.
     */
    const auto speed = 4. * std::tan(radians * .25);
    const auto step  = std::min(
        .25 * std::numbers::pi, 4. * std::asin(std::sqrt(std::min(1., .5 * budget / radius))));
    const auto count = std::ceil(speed / step);
    if (!(count >= 1. && count <= kVertexLimit)) {
        return 0;
    }
    const auto sine = std::sin(.25 * speed / count);
    error           = 2. * radius * sine * sine;
    return unsigned(count);
}

/**
 * @brief Discards an incomplete mesh at any failure point.
 * @param status Reason for refusal.
 * @return Empty render buffers.
 */
RenderMesh Reject(MeshStatus status) {
    RenderMesh result;
    result.status_ = status;
    return result;
}
}

/**
 * @brief Samples an entire rotation without storing a dense tensor grid of derivatives.
 * @param tolerance Chord and packing budget in model units.
 * @return Complete consistently wound triangles, or empty buffers with failure status.
 */
RenderMesh RevolvedSheet::Triangulate(double tolerance) const {
    if (faces_.empty() || !(tolerance > residual_) || !std::isfinite(tolerance)) {
        return {};
    }
    if (WorkScope::Cancelled()) {
        return Reject(MeshStatus::CANCELLED);
    }
    const double bound   = std::min(tolerance, limit_);
    const double budget  = .4 * (bound - residual_);
    const auto   spans   = unsigned(faces_.front().ControlNet()->basis_[0].Count() / 2);
    double       angular = 0., meridian = 0., packing = 0.;
    const auto   steps = AngularSteps(angle_ / spans, radius_, budget, angular);
    if (!steps || steps * spans >= kVertexLimit) {
        return Reject(MeshStatus::BUDGET);
    }
    const Index columns = 1 + steps * spans;
    /*
     * Keep only the varying parameter samples. Both charts on a full
     * circle use the same list even when a pole is numerically ill-conditioned.
     */
    std::vector<double>     samples, stations;
    std::vector<glm::dvec4> controls;
    std::vector<Index>      offsets{0};
    offsets.reserve(1 + faces_.size() / panels_);
    const auto maxRows = kVertexLimit / columns / panels_;
    if (faces_.size() / panels_ > maxRows / 2) {
        return Reject(MeshStatus::BUDGET);
    }
    for (std::size_t f = 0; f < faces_.size(); f += panels_) {
        if (WorkScope::Cancelled()) {
            return Reject(MeshStatus::CANCELLED);
        }
        const auto& net = *faces_[f].ControlNet();
        controls.clear();
        for (std::size_t j = 0; j < net.controls_.size(); j += net.basis_[0].Count()) {
            controls.push_back(net.controls_[j]);
        }
        if (!Detail::WallStations(net.basis_[1], controls, budget, stations, meridian) ||
            samples.size() + stations.size() > maxRows) {
            return Reject(MeshStatus::BUDGET);
        }
        samples.insert(samples.end(), stations.begin(), stations.end());
        offsets.push_back(Index(samples.size()));
    }

    RenderMesh mesh;
    mesh.origin_    = origin_;
    const auto size = samples.size() * panels_ * columns;
    mesh.positions_.reserve(size);
    mesh.normals_.reserve(size);
    mesh.uvs_.reserve(size);
    mesh.weld_.reserve(size);
    const auto triangles = 2 * (samples.size() * panels_ - faces_.size()) * (columns - 1);
    mesh.triangles_.reserve(triangles);
    mesh.triangle_faces_.reserve(triangles);
    std::vector<Index>            corners(points_.size(), UINT32_MAX);
    std::vector<Detail::WallSeam> seams(topology_.Edges().Ids().size());
    for (Index f = 0; f < faces_.size(); ++f) {
        const auto& wall = walls_[f];
        const auto& net  = *faces_[f].ControlNet();
        const auto  u = net.basis_[0].Range(), v = net.basis_[1].Range();
        const auto  first = offsets[f / panels_], rows = offsets[f / panels_ + 1] - first;
        Detail::TensorEvaluator evaluator(net);
        const auto              emit = [&](glm::uvec3 tri) {
            if (wall.reversed_) {
                std::swap(tri.y, tri.z);
            }
            if (!Detail::WallTriangle(mesh, tri)) {
                return false;
            }
            mesh.triangles_.push_back(tri);
            mesh.triangle_faces_.push_back(f);
            return true;
        };
        for (Index j = 0; j < rows; ++j) {
            const auto t      = samples[first + j];
            const bool bottom = j == 0, top = j + 1 == rows;
            const bool pole =
                (bottom && wall.edges_.x == UINT32_MAX) || (top && wall.edges_.z == UINT32_MAX);
            for (Index i = 0; i < columns; ++i) {
                const auto id = Index(mesh.positions_.size());
                if (!(id % 1024) && WorkScope::Cancelled()) {
                    return Reject(MeshStatus::CANCELLED);
                }
                const bool left = i == 0, right = i + 1 == columns;
                const auto fraction = double(i) / (columns - 1);
                auto       jet      = evaluator.Evaluate(std::lerp(u.x, u.y, fraction), t, pole);
                if (!jet) {
                    return Reject(MeshStatus::SINGULAR);
                }
                if (pole) {
                    /*
                     * The azimuthal tangent vanishes at a pole. Its inward
                     * first variation supplies the one-sided limiting normal.
                     */
                    jet->du_ = bottom ? jet->duv_ : -jet->duv_;
                }
                auto normal = jet->Normal();
                if (!normal) {
                    return Reject(MeshStatus::SINGULAR);
                }
                auto  p      = jet->point_ - origin_;
                Index leader = id;
                if (pole || ((bottom || top) && (left || right))) {
                    const auto vertex = wall.corners_[bottom ? (left ? 0 : 1) : (left ? 3 : 2)];
                    p                 = points_[vertex] - origin_;
                    auto& stored      = corners[vertex];
                    if (stored == UINT32_MAX) {
                        stored = id;
                    }
                    leader = stored;
                } else if (bottom || top) {
                    leader = seams[wall.edges_[bottom ? 0 : 2]].Weld(id, i - 1, 1, columns - 2);
                } else if (left || right) {
                    leader = seams[wall.edges_[left ? 3 : 1]].Weld(id, j - 1, columns, rows - 2);
                }
                if (leader > id) {
                    return Reject(MeshStatus::TOPOLOGY);
                }
                const auto packed = leader == id ? glm::vec3(p) : mesh.positions_[leader];
                const auto gap    = glm::distance(Point(packed), jet->point_ - origin_);
                if (!std::isfinite(gap)) {
                    return Reject(MeshStatus::PRECISION);
                }
                packing = std::max(packing, gap);
                mesh.positions_.push_back(packed);
                mesh.normals_.emplace_back(wall.reversed_ ? -*normal : *normal);
                mesh.uvs_.emplace_back(fraction, (t - v.x) / (v.y - v.x));
                mesh.weld_.push_back(leader);
                if (!i || !j) {
                    continue;
                }
                const auto a = id - columns - 1, b = id - columns, d = id - 1;
                if ((!(j == 1 && wall.edges_.x == UINT32_MAX) && !emit({a, b, id})) ||
                    (!pole && !emit({a, id, d}))) {
                    return Reject(MeshStatus::TOPOLOGY);
                }
            }
        }
    }
    mesh.deviation_ = angular + meridian + packing;
    if (!(mesh.deviation_ <= bound)) {
        return Reject(MeshStatus::PRECISION);
    }
    if (WorkScope::Cancelled()) {
        return Reject(MeshStatus::CANCELLED);
    }
    mesh.status_ = MeshStatus::SUCCESS;
    return mesh;
}

}
