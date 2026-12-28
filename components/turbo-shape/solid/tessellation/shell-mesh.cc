/**
 * @file shell-mesh.cc
 * @brief Packs arbitrary planar shells with independent UV charts at shared vertices.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "solid/topo/body-data.h"
#include "solid/topo/shell-audit.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Packs one vertex per use while keeping the original positions as canonical indices.
 * @param data Oriented planar shell carrying use-indexed triangles.
 * @param tolerance Maximum float packing error.
 * @param origin Local origin for the display buffer.
 * @return A complete indexed display mesh or a precision failure.
 */
RenderMesh PackShell(const BodyData& data, double tolerance, const glm::dvec3& origin) {
    const auto reject = [] {
        RenderMesh failure;
        failure.status_ = MeshStatus::PRECISION;
        return failure;
    };
    const auto& shell = data.shell_;
    const auto  count = shell.uses_.size();
    RenderMesh  mesh;
    mesh.origin_ = origin;
    mesh.weld_.resize(count);
    mesh.positions_.resize(count);
    mesh.uvs_.resize(count);
    mesh.normals_.resize(count);
    mesh.triangles_.reserve(data.triangles_.size());
    std::vector<glm::dvec3> local;
    local.reserve(shell.vertices_.size());
    for (const auto& p : shell.vertices_) {
        const auto q = p - origin;
        if (std::max({std::abs(q.x), std::abs(q.y), std::abs(q.z)}) >
            std::numeric_limits<float>::max()) {
            return reject();
        }
        const glm::dvec3 rounded{glm::vec3(q)};
        const auto error = std::max(glm::length(q - rounded), glm::length((origin + rounded) - p));
        if (!(error <= tolerance)) {
            return reject();
        }
        mesh.deviation_ = std::max(error, mesh.deviation_);
        local.push_back(rounded);
    }

    if (shell.seams_ && !shell.seams_->Corners().empty()) {
        const auto corners = shell.seams_->Corners();
        for (std::size_t i = 0; i < count; ++i) {
            const auto v   = shell.uses_[i].vertex_;
            const auto gap = glm::distance(corners[i], origin + local[v]);
            if (!(gap <= tolerance)) {
                return reject();
            }
            mesh.deviation_ = std::max(mesh.deviation_, gap);
        }
    }

    /*
     * Rounding can close a gap even if each individual position meets its error budget.
     */
    if (mesh.deviation_ > 0. && !SeparatedShell(local, data.triangles_, {}, 0.)) {
        return reject();
    }
    std::vector<unsigned char> seen(local.size());
    std::vector<std::uint32_t> remap(count);
    auto                       extra = std::uint32_t(local.size());
    for (const auto& face : shell.faces_) {
        const auto  first = shell.loops_[face.first_].first_;
        const auto& last  = shell.loops_[face.first_ + face.size_ - 1];
        const auto  end   = last.first_ + last.size_;
        auto        low = shell.uses_[first].uv_, high = low;
        for (auto u = first + 1; u < end; ++u) {
            low  = glm::min(low, shell.uses_[u].uv_);
            high = glm::max(high, shell.uses_[u].uv_);
        }
        const auto normal = glm::cross(face.plane_.du_, face.plane_.dv_);
        for (auto u = first; u < end; ++u) {
            const auto& use         = shell.uses_[u];
            const auto  v           = use.vertex_;
            const auto  target      = seen[v] ? extra++ : v;
            seen[v]                 = 1;
            remap[u]                = target;
            mesh.weld_[target]      = v;
            mesh.positions_[target] = local[v];
            mesh.normals_[target]   = normal;
            mesh.uvs_[target]       = (use.uv_ - low) / (high - low);
        }
    }
    for (std::size_t i = 0; i < data.triangles_.size(); ++i) {
        const auto t = data.triangles_[i], c = data.corners_[i];
        const auto cross = glm::cross(local[t.y] - local[t.x], local[t.z] - local[t.x]);
        if (!(glm::dot(cross, glm::dvec3(mesh.normals_[remap[c.x]])) > 0.)) {
            return reject();
        }
        mesh.triangles_.emplace_back(remap[c.x], remap[c.y], remap[c.z]);
    }
    mesh.status_ = MeshStatus::SUCCESS;
    return mesh;
}
}

}
