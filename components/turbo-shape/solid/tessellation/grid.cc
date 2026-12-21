/**
 * @file grid.cc
 * @brief Builds render triangles with separate seam attributes and exact geometric weld indices.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "grid.h"

#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <limits>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
/**
 * @brief Counts collapsed ends along a single parameter direction.
 * @param sides Flags for four boundary lines.
 * @param d Direction normal to the boundary in parameter space.
 * @return Number of collapsed ends.
 */
std::size_t Ends(const std::array<bool, 4>& sides, int d) noexcept {
    return std::size_t(sides[2 * d]) + std::size_t(sides[2 * d + 1]);
}
}

/**
 * @brief Verifies the rectangular lattice and its reduced pole fans.
 * @param options Requested triangle limit.
 * @return True if all sizes are representable and supported.
 */
bool Grid::Fits(const TessellationOptions& options) const noexcept {
    const auto [u, v] = steps_;
    if (!u || !v || u >= UINT32_MAX || v >= UINT32_MAX || (u + 1) > UINT32_MAX / (v + 1)) {
        return false;
    }
    if ((Ends(poles_, 0) && Ends(poles_, 1)) || (u == 1 && Ends(poles_, 0) == 2) ||
        (v == 1 && Ends(poles_, 1) == 2)) {
        return false;
    }
    const auto faces = 2 * std::uint64_t(u) * v - Ends(poles_, 0) * v - Ends(poles_, 1) * u;
    return faces && faces <= options.max_triangles_ && faces <= UINT32_MAX;
}

/**
 * @brief Sizes all per-vertex streams exactly once.
 * @param mesh Candidate buffers to populate.
 * @param options Precision origin and sampling constraints.
 */
void Grid::Allocate(RenderMesh& mesh, const TessellationOptions& options) const {
    const auto count = (steps_[0] + 1) * (steps_[1] + 1);
    mesh.origin_     = options.origin_;
    mesh.positions_.resize(count);
    mesh.normals_.resize(count);
    mesh.uvs_.resize(count);
    mesh.weld_.resize(count);
}

/**
 * @brief Joins periodic positions and emits one triangle per pole sector.
 * @param mesh Complete position, normal and UV streams.
 * @return Failure for an unrepresentable triangle or inconsistent normal orientation.
 */
MeshStatus Grid::Connect(RenderMesh& mesh) const {
    const auto [u, v] = steps_;
    const auto stride = u + 1;
    mesh.triangles_.reserve(2 * u * v - Ends(poles_, 0) * v - Ends(poles_, 1) * u);
    for (std::size_t j = 0; j <= v; ++j) {
        for (std::size_t i = 0; i <= u; ++i) {
            const auto index       = j * stride + i;
            const bool poleU       = (!i && poles_[0]) || (i == u && poles_[1]);
            const bool poleV       = (!j && poles_[2]) || (j == v && poles_[3]);
            const auto row         = poleU || (closed_[1] && j == v) ? 0 : j;
            const auto col         = poleV || (closed_[0] && i == u) ? 0 : i;
            const auto canonical   = std::uint32_t(row * stride + col);
            mesh.weld_[index]      = canonical;
            mesh.positions_[index] = mesh.positions_[canonical];
        }
    }

    /*
     * A cell with two UV corners at the same pole contributes one triangle.
     * Attribute copies may differ, but the surviving edges use shared positions.
     */
    const auto append = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c) {
        const auto& id = mesh.weld_;
        if (id[a] == id[b] || id[b] == id[c] || id[a] == id[c]) {
            return true;
        }
        const auto& p    = mesh.positions_;
        const auto& n    = mesh.normals_;
        const auto  ab   = glm::dvec3(p[b]) - glm::dvec3(p[a]),
                   ac    = glm::dvec3(p[c]) - glm::dvec3(p[a]);
        const auto cross = glm::cross(ab, ac);
        if (!(glm::dot(cross, glm::dvec3(n[a] + n[b] + n[c])) > 0.)) {
            return false;
        }
        mesh.triangles_.emplace_back(a, b, c);
        return true;
    };
    for (std::size_t j = 0; j < v; ++j) {
        for (std::size_t i = 0; i < u; ++i) {
            const auto a = std::uint32_t(j * stride + i), c = std::uint32_t(a + stride);
            if (!append(a, a + 1, c + 1) || !append(a, c + 1, c)) {
                return MeshStatus::TOPOLOGY;
            }
        }
    }
    return mesh.triangles_.size() == 2 * u * v - Ends(poles_, 0) * v - Ends(poles_, 1) * u
               ? MeshStatus::SUCCESS
               : MeshStatus::TOPOLOGY;
}
}

/**
 * @brief Uses the built-in limits for a single bounded surface.
 * @param tolerance Maximum sampled deviation in world units.
 * @return Render buffers or a failure status.
 */
RenderMesh Surface::Triangulate(double tolerance) const {
    TessellationOptions options;
    options.tolerance_ = tolerance;
    return Triangulate(options);
}

/**
 * @brief Validates bounds before planning and publishes only complete buffers.
 * @param options Accuracy and limits.
 * @return Display-only triangle data, preserving the immutable source.
 */
RenderMesh Surface::Triangulate(const TessellationOptions& options) const {
    if (!*this || !(options.tolerance_ > 0.) || !std::isfinite(options.tolerance_) ||
        !options.max_triangles_ || !Detail::Finite(options.origin_)) {
        return {};
    }
    Detail::Grid grid;
    for (int d = 0; d < 2; ++d) {
        const auto& domain = domain_.range_[d];
        if (!domain && !options.bounds_) {
            return {};
        }
        const auto range = options.bounds_ ? (*options.bounds_)[d] : *domain;
        if (!(range.x < range.y) || !std::isfinite(range.y - range.x) ||
            (domain && (range.x < domain->x || range.y > domain->y)) || !options.segments_[d]) {
            return {};
        }
        grid.bounds_[d] = range;
        grid.closed_[d] = domain && domain_.period_[d] > 0. && range == *domain;
        grid.steps_[d]  = std::max(options.segments_[d], grid.closed_[d] ? 4u : 1u);
    }
    RenderMesh  mesh;
    const auto* axial  = std::get_if<AxialForm>(Form());
    MeshStatus  status = axial ? Detail::SampleAxial(*axial, grid, options, mesh)
                               : Detail::SamplePatch(*this, grid, options, mesh);
    if (status == MeshStatus::SUCCESS) {
        status = grid.Connect(mesh);
    }
    if (status != MeshStatus::SUCCESS) {
        RenderMesh failure;
        failure.status_ = status;
        return failure;
    }
    mesh.status_ = status;
    return mesh;
}

}
