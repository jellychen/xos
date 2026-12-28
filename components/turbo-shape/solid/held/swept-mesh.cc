/**
 * @file swept-mesh.cc
 * @brief Packs paired curve stations as oriented strips with shared endpoint welds.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "swept-sheet.h"

#include "wall-sampling.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Point = glm::dvec3;
using Index = std::uint32_t;
}

/**
 * @brief Samples both rims at common parameters and packs the shared wall stations.
 * @param tolerance Maximum combined position and chord error in model units.
 * @return Complete strip mesh or an explicit failure with empty buffers.
 */
RenderMesh SweptSheet::Triangulate(double tolerance) const {
    if (faces_.empty() || !std::isfinite(tolerance) || !(tolerance > residual_)) {
        return {};
    }
    if (!layout_.empty()) {
        return MeshPath(tolerance);
    }
    const auto reject = [](MeshStatus status) {
        RenderMesh failure;
        failure.status_ = status;
        return failure;
    };
    if (WorkScope::Cancelled()) {
        return reject(MeshStatus::CANCELLED);
    }
    RenderMesh mesh;
    mesh.origin_ = origin_;
    mesh.positions_.reserve(4 * faces_.size());
    mesh.normals_.reserve(4 * faces_.size());
    mesh.uvs_.reserve(4 * faces_.size());
    mesh.weld_.reserve(4 * faces_.size());
    mesh.triangles_.reserve(2 * faces_.size());
    mesh.triangle_faces_.reserve(2 * faces_.size());
    std::vector<Index>  leaders(points_.size(), UINT32_MAX);
    std::vector<double> stations;
    const double        bound = std::min(tolerance, limit_);
    const double        limit = .8 * (bound - residual_);
    double              chord = 0., packing = 0.;
    for (Index f = 0; f < faces_.size(); ++f) {
        if (f % 64 == 0 && WorkScope::Cancelled()) {
            return reject(MeshStatus::CANCELLED);
        }
        const auto& face = faces_[f];
        const auto& net  = *face.ControlNet();
        if (!Detail::WallStations(
                net.basis_[0],
                std::span(net.controls_).first(net.basis_[0].Count()),
                limit,
                stations,
                chord) ||
            mesh.positions_.size() / 2 + stations.size() > Detail::kStationLimit) {
            return reject(MeshStatus::BUDGET);
        }
        const auto  u = net.basis_[0].Range(), v = net.basis_[1].Range();
        const auto& loop = std::get<0>(topology_.FaceLoops(f)->front());
        for (std::size_t i = 0; i < stations.size(); ++i) {
            if (i && i % 1024 == 0 && WorkScope::Cancelled()) {
                return reject(MeshStatus::CANCELLED);
            }
            const auto t      = stations[i];
            const auto jet    = face.Jet(t, v.x, 1);
            const auto normal = jet ? jet->Normal() : std::nullopt;
            const auto top    = face.Point(t, v.y);
            if (!normal || !top) {
                return reject(MeshStatus::SINGULAR);
            }
            const bool  end  = i == 0 || i + 1 == stations.size();
            const auto  rail = end ? topology_.EdgeVertices(loop[i ? 2 : 0].first) : std::nullopt;
            const Index at   = Index(mesh.positions_.size());
            for (unsigned side = 0; side < 2; ++side) {
                const auto      original = side ? *top : jet->point_;
                const auto      point    = rail ? *VertexPoint((*rail)[side]) : original;
                const glm::vec3 packed(point - origin_);
                Index           leader = at + side;
                if (rail) {
                    auto& first = leaders[(*rail)[side]];
                    if (first == UINT32_MAX) {
                        first = leader;
                    }
                    leader = first;
                }
                const double gap = glm::distance(Point(packed), original - origin_);
                if (!std::isfinite(gap)) {
                    return reject(MeshStatus::PRECISION);
                }
                packing = std::max(packing, gap);
                mesh.positions_.push_back(packed);
                mesh.normals_.emplace_back(*normal);
                mesh.weld_.push_back(leader);
                mesh.uvs_.emplace_back((t - u.x) / (u.y - u.x), side);
            }
            if (i) {
                for (const auto tri :
                     {glm::uvec3(at - 2, at, at + 1), glm::uvec3(at - 2, at + 1, at - 1)}) {
                    if (!Detail::WallTriangle(mesh, tri)) {
                        return reject(MeshStatus::TOPOLOGY);
                    }
                    mesh.triangles_.push_back(tri);
                    mesh.triangle_faces_.push_back(f);
                }
            }
        }
    }
    mesh.deviation_ = chord + packing;
    if (!(mesh.deviation_ <= bound)) {
        return reject(MeshStatus::PRECISION);
    }
    if (WorkScope::Cancelled()) {
        return reject(MeshStatus::CANCELLED);
    }
    mesh.status_ = MeshStatus::SUCCESS;
    return mesh;
}

}
