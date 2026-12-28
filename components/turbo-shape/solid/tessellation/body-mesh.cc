/**
 * @file body-mesh.cc
 * @brief Splits sharp render corners without changing the topology of an extruded solid.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "render-mesh.h"
#include "solid/runtime/work-scope.h"
#include "solid/topo/ball-form.h"
#include "solid/topo/periodic-turn.h"
#include "solid/topo/patch-shell.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
/**
 * @brief Reports a rejected body mesh without exposing incomplete streams.
 * @param status Failure reason.
 * @return Empty result with the supplied status.
 */
RenderMesh Failure(MeshStatus status) {
    RenderMesh mesh;
    mesh.status_ = status;
    return mesh;
}
}

/**
 * @brief Reserves enough space for certified seam errors in the default preview.
 * @return Complete render mesh or an empty failure.
 */
RenderMesh Body::Triangulate() const {
    const auto& g = Shell().geometry_;
    return Triangulate(g ? std::max(.01, 3. * g->gap_) : .01);
}

/**
 * @brief Expands welded triangles into cap and wall vertices with independent normals and UVs.
 * @param tolerance Maximum combined approximation, seam and packing error.
 * @param origin Reference point for local floats.
 * @return Complete render data or a diagnostic without partial buffers.
 */
RenderMesh Body::Triangulate(double tolerance, const glm::dvec3& origin) const {
    if (!data_ || !std::isfinite(tolerance) || !(tolerance > 0.) ||
        !std::isfinite(glm::length(origin))) {
        return {};
    }
    if (WorkScope::Cancelled()) {
        return Failure(MeshStatus::CANCELLED);
    }
    if (const auto& g = data_->shell_.geometry_; g && g->ball_) {
        return g->ball_->Mesh(tolerance, origin);
    }
    if (const auto& g = data_->shell_.geometry_; g && g->turn_) {
        return g->turn_->Mesh(tolerance, origin);
    }
    if (data_->shell_.geometry_) {
        return Detail::MeshPatches(data_->shell_, tolerance, origin);
    }
    if (!data_->corners_.empty()) {
        return Detail::PackShell(*data_, tolerance, origin);
    }
    const auto& s     = *data_->section_;
    const auto& shell = data_->shell_;
    const auto  n     = std::uint32_t(s.points_.size());
    RenderMesh  mesh;
    mesh.origin_ = origin;
    mesh.positions_.resize(6 * n);
    mesh.normals_.resize(6 * n);
    mesh.uvs_.resize(6 * n);
    mesh.weld_.resize(6 * n);
    mesh.triangles_.reserve(data_->triangles_.size());
    const double limit =
        std::min(tolerance, .125 * std::min(s.clearance_, std::abs(data_->height_)));
    for (std::uint32_t i = 0; i < 2 * n; ++i) {
        const auto       local = shell.vertices_[i] - origin;
        constexpr double kMax  = std::numeric_limits<float>::max();
        if (std::max({std::abs(local.x), std::abs(local.y), std::abs(local.z)}) > kMax) {
            return Failure(MeshStatus::PRECISION);
        }
        const glm::vec3 packed(local);
        const auto      error = std::max(
            glm::length(glm::dvec3(packed) - local),
            glm::length((origin + glm::dvec3(packed)) - shell.vertices_[i]));
        if (!(error <= limit)) {
            return Failure(MeshStatus::PRECISION);
        }
        mesh.deviation_    = std::max(mesh.deviation_, error);
        mesh.positions_[i] = packed;
        mesh.normals_[i]   = i < n ? -s.normal_ : s.normal_;
        mesh.uvs_[i]       = (s.points_[i % n] - s.low_) / (s.high_ - s.low_);
        mesh.weld_[i]      = i;
    }
    const auto capCount = 2 * s.fill_.size();
    mesh.triangles_.insert(
        mesh.triangles_.end(), data_->triangles_.begin(), data_->triangles_.begin() + capCount);
    for (std::uint32_t i = 0; i < n; ++i) {
        const auto  base   = 2 * n + 4 * i;
        const auto& plane  = shell.faces_[2 + i].plane_;
        const auto  normal = glm::normalize(glm::cross(plane.du_, plane.dv_));
        for (unsigned j = 0; j < 4; ++j) {
            const auto& use           = shell.uses_[base + j];
            mesh.weld_[base + j]      = use.vertex_;
            mesh.positions_[base + j] = mesh.positions_[use.vertex_];
            mesh.normals_[base + j]   = normal;
            mesh.uvs_[base + j]       = use.uv_;
        }
        mesh.triangles_.emplace_back(base, base + 1, base + 2);
        mesh.triangles_.emplace_back(base, base + 2, base + 3);
    }

    /*
     * Even a large user tolerance must not permit a singular or flipped display triangle.
     */
    for (const auto t : mesh.triangles_) {
        const glm::dvec3 a(mesh.positions_[t.x]), b(mesh.positions_[t.y]), c(mesh.positions_[t.z]);
        if (!(glm::dot(glm::cross(b - a, c - a), glm::dvec3(mesh.normals_[t.x])) > 0.)) {
            return Failure(MeshStatus::PRECISION);
        }
    }
    mesh.status_ = MeshStatus::SUCCESS;
    return mesh;
}

}
