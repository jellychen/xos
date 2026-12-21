/**
 * @file circular-mesh.cc
 * @brief Builds welded disk and annulus patches with a bounded circular chord error.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "chord.h"

#include "solid/topo/circular-sheet.h"

#include <limits>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
/**
 * @brief Produces an empty diagnostic without exposing partial streams.
 * @param reason Failure detected while preparing the display mesh.
 * @return Failed mesh with empty buffers.
 */
RenderMesh Failure(MeshStatus reason) {
    RenderMesh result;
    result.status_ = reason;
    return result;
}
}

/**
 * @brief Pairs both rings by angle so the annular strip cannot cross itself.
 * @param tolerance Maximum chord and packing error in model units.
 * @param origin Position offset for local float storage.
 * @return Complete indexed disk or annulus with normalized planar UVs.
 */
RenderMesh CircularSheet::Triangulate(double tolerance, const glm::dvec3& origin) const {
    if (!*this || !(tolerance > 0.) || !std::isfinite(tolerance)) {
        return {};
    }

    /*
     * Use a common angular partition for both radii. The analytic inner seam remains
     * independent and needs no duplicate attribute vertex in the planar UV chart.
     */
    constexpr double kTurn   = 2. * std::numbers::pi;
    const auto       center  = plane_.origin_ - origin;
    const double     extent  = glm::length(center) + radius_;
    const double     packing = std::numeric_limits<float>::epsilon() * extent;
    const bool       hole    = inner_radius_ > 0.;
    if (!(extent <= std::numeric_limits<float>::max() && packing < tolerance &&
          radius_ - inner_radius_ > 4. * packing && (!hole || inner_radius_ > 4. * packing))) {
        return Failure(MeshStatus::PRECISION);
    }
    const auto count = Detail::Intervals(radius_, kTurn, tolerance - packing);
    if (count > (hole ? 1'000'000u : 2'000'000u)) {
        return Failure(MeshStatus::BUDGET);
    }
    const auto   n      = unsigned(count);
    const double step   = kTurn / n;
    const auto   normal = glm::normalize(glm::cross(plane_.du_, plane_.dv_));
    const auto   size   = hole ? 2 * n : n + 1;
    RenderMesh   mesh;
    mesh.origin_    = origin;
    mesh.deviation_ = packing + Detail::Sag(radius_, step);
    if (mesh.deviation_ > tolerance) {
        return Failure(MeshStatus::PRECISION);
    }
    mesh.positions_.resize(size);
    mesh.normals_.assign(size, glm::vec3(normal));
    mesh.uvs_.resize(size);
    mesh.weld_.resize(size);
    mesh.triangles_.reserve(hole ? 2 * n : n);
    if (!hole) {
        mesh.positions_[n] = glm::vec3(center);
        mesh.uvs_[n]       = glm::vec2(.5f);
        mesh.weld_[n]      = n;
    }

    /*
     * Outer edges advance counterclockwise. Inner boundary edges run in reverse.
     */
    for (unsigned i = 0; i < n; ++i) {
        const unsigned   j = i + 1 == n ? 0 : i + 1;
        const glm::dvec2 unit{std::cos(i * step), std::sin(i * step)};
        const auto       radial = unit.x * plane_.du_ + unit.y * plane_.dv_;
        mesh.positions_[i]      = glm::vec3(center + radius_ * radial);
        mesh.uvs_[i]            = glm::vec2(.5 + .5 * unit);
        mesh.weld_[i]           = i;
        if (hole) {
            mesh.positions_[n + i] = glm::vec3(center + inner_radius_ * radial);
            mesh.uvs_[n + i]       = glm::vec2(.5 + (.5 * inner_radius_ / radius_) * unit);
            mesh.weld_[n + i]      = n + i;
            mesh.triangles_.emplace_back(i, j, n + i);
            mesh.triangles_.emplace_back(n + i, j, n + j);
        } else {
            mesh.triangles_.emplace_back(i, j, n);
        }
    }

    /*
     * Test actual packed coordinates. Each ring must advance monotonically in
     * projection, even at large offsets where float packing could collapse a sector.
     */
    const auto& p = mesh.positions_;
    for (unsigned i = 0; i < (hole ? 2 * n : n); ++i) {
        const unsigned j = (i + 1) % n ? i + 1 : i + 1 - n;
        const auto     a = glm::dvec3(p[i]) - center;
        const auto     b = glm::dvec3(p[j]) - center;
        if (!(glm::dot(glm::cross(a, b), normal) > 0.)) {
            return Failure(MeshStatus::PRECISION);
        }
    }
    for (const auto t : mesh.triangles_) {
        const auto a = glm::dvec3(p[t.x]);
        const auto b = glm::dvec3(p[t.y]);
        const auto c = glm::dvec3(p[t.z]);
        if (!(glm::dot(glm::cross(b - a, c - a), normal) > 0.)) {
            return Failure(MeshStatus::PRECISION);
        }
    }
    mesh.status_ = MeshStatus::SUCCESS;
    return mesh;
}

}
