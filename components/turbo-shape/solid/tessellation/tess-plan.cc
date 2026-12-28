/**
 * @file tess-plan.cc
 * @brief Evaluates native display charts and audits the welded result before publication.
 * @details C++20 adaptation of SolidCore solidcore-tess and cad-mesh. See solid/NOTICE.
 */

#include "display-rules.h"
#include "solid/topo/shell-audit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
using Point = glm::dvec3;

/**
 * @brief Evaluates the regular unit normal or its first nonzero limit at a two-pole chart.
 * @param s Native parameter support.
 * @param uv Surface coordinates.
 * @param jet Already computed first partials.
 * @return Unit normal or no value at an unresolved singularity.
 */
std::optional<Point> Direction(const Surface& s, glm::dvec2 uv, const SurfaceJet& jet) noexcept {
    if (const auto normal = jet.Normal()) {
        return normal;
    }
    const auto& range = s.Domain().range_[1];
    if (!range || (uv.y != range->x && uv.y != range->y)) {
        return {};
    }
    const auto second = s.Jet(uv.x, uv.y, 2);
    if (!second) {
        return {};
    }
    auto limit = *second;
    limit.du_  = uv.y == range->x ? limit.duv_ : -limit.duv_;
    return limit.Normal();
}
}

/**
 * @brief Counts face-local display vertices.
 * @return Total vertices including copies at seams.
 */
std::size_t TessPlan::VertexCount() const noexcept {
    std::size_t total = 0;
    for (const auto& f : faces_) {
        total += f.uv_.size();
    }
    return total;
}

/**
 * @brief Reports facets whose three indices refer to local UVs.
 * @param count Number of faces to report.
 * @return Coverage in boundary order.
 */
std::vector<bool> TessPlan::FacesWithTriangles(std::size_t count) const {
    std::vector<bool> flags(count, false);
    for (const auto& f : faces_) {
        if (f.face_ < count &&
            std::ranges::any_of(f.triangles_, [&](auto t) { return f.HasNodes(t); })) {
            flags[f.face_] = true;
        }
    }
    return flags;
}

/**
 * @brief Lifts native parameters and applies the geometric seam and normal rules.
 * @param face Plan face index.
 * @param node Local vertex index.
 * @return World position and oriented normal, or no value on failure.
 */
std::optional<std::pair<Point, Point>> TessPlan::Node(std::size_t face, std::size_t node)
    const noexcept {
    if (face >= faces_.size()) {
        return {};
    }
    const auto& f = faces_[face];
    if (node >= f.uv_.size() || f.surface_ >= surfaces_.size()) {
        return {};
    }
    const auto& surface = surfaces_[f.surface_];
    const auto  uv      = f.uv_[node];
    const auto  jet     = surface.Jet(uv.x, uv.y, 1);
    if (!jet) {
        return {};
    }
    const auto n = Direction(surface, uv, *jet);
    if (!n) {
        return {};
    }
    /*
     * The tensor point and derivative routines round separately in SMLib.
     * Edge nodes keep the common 3D sample even when the two trims round apart.
     */
    const auto p =
        node < f.fixed_.size() ? std::optional{f.fixed_[node]} : surface.Point(uv.x, uv.y);
    if (!p || !std::isfinite(p->x) || !std::isfinite(p->y) || !std::isfinite(p->z)) {
        return {};
    }
    return std::pair{*p, f.flip_ ? -*n : *n};
}

/**
 * @brief Evaluates the plan in face order with fixed boundary positions.
 * @return Contiguous CPU streams with global triangle indices.
 */
std::optional<DisplayMesh> TessPlan::Evaluate() const {
    const auto total = VertexCount();
    if (!total || total > UINT32_MAX) {
        return {};
    }
    std::size_t count = 0;
    for (const auto& face : faces_) {
        count += face.triangles_.size();
    }
    DisplayMesh out;
    out.positions_.reserve(total);
    out.normals_.reserve(total);
    out.triangles_.reserve(count);
    out.triangle_faces_.reserve(count);
    for (std::size_t i = 0; i < faces_.size(); ++i) {
        const auto& face = faces_[i];
        const auto  base = std::uint32_t(out.positions_.size());
        if (face.fixed_.size() > face.uv_.size() || face.triangles_.empty()) {
            return {};
        }
        for (std::size_t j = 0; j < face.uv_.size(); ++j) {
            const auto sample = Node(i, j);
            if (!sample) {
                return {};
            }
            out.positions_.push_back(sample->first);
            out.normals_.push_back(sample->second);
        }
        for (const auto t : face.triangles_) {
            if (!face.HasNodes(t)) {
                return {};
            }
            out.triangles_.push_back(t + base);
            out.triangle_faces_.push_back(face.face_);
        }
    }
    return out;
}

namespace Detail {
/**
 * @brief Checks native lifts, winding, welded vertex fans and unintended geometric contacts.
 * @param plan Complete candidate plan.
 * @param chord Maximum boundary lift discrepancy.
 * @return True only if it is safe to publish all faces together.
 */
bool CheckDisplay(const TessPlan& plan, double chord) {
    auto mesh = plan.Evaluate();
    if (!mesh) {
        return false;
    }
    auto&                                          points = mesh->positions_;
    std::vector<std::uint32_t>                     remap(points.size());
    std::map<std::array<double, 3>, std::uint32_t> fixed;
    std::uint32_t                                  count = 0;
    std::size_t                                    base  = 0;
    for (const auto& face : plan.faces_) {
        const auto& s = plan.surfaces_[face.surface_];
        for (std::size_t j = 0; j < face.uv_.size(); ++j) {
            const auto p = points[base + j];
            if (j < face.fixed_.size()) {
                const auto uv     = face.uv_[j];
                const auto lifted = s.Point(uv.x, uv.y);
                if (!lifted || !(glm::distance(*lifted, p) <= chord)) {
                    return false;
                }
                const auto [it, added] = fixed.try_emplace(std::array{p.x, p.y, p.z}, count);
                if (!added) {
                    remap[base + j] = it->second;
                    continue;
                }
            }
            remap[base + j] = count;
            points[count++] = p;
        }
        base += face.uv_.size();
    }
    points.resize(count);
    for (auto& t : mesh->triangles_) {
        const auto normal = mesh->normals_[t.x] + mesh->normals_[t.y] + mesh->normals_[t.z];
        t                 = {remap[t.x], remap[t.y], remap[t.z]};
        const auto area   = glm::cross(points[t.y] - points[t.x], points[t.z] - points[t.x]);
        if (!(glm::dot(normal, area) > 0.)) {
            return false;
        }
    }
    return ClosedTriangleFans(count, mesh->triangles_) &&
           SeparatedShell(points, mesh->triangles_, {}, 0.);
}
}

}
