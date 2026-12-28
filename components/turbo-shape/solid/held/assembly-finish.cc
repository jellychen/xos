/**
 * @file assembly-finish.cc
 * @brief Rebuilds outward loops, exact line trims and first-appearance numbering.
 * @details C++20 adaptation of SolidCraft and SolidCore. See solid/NOTICE.
 */

#include "held-kernel.h"

#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {

/**
 * @brief Checks both coordinates of a trim point.
 * @param p Surface coordinates.
 * @return True for finite values only.
 */
bool Finite(glm::dvec2 p) {
    return std::isfinite(p.x) && std::isfinite(p.y);
}

/**
 * @brief Applies the affine plane inverse used for exact linear pcurves.
 * @param plane Natural chart of the edited face.
 * @param point Spatial endpoint of the segment.
 * @return Projected UV, nonfinite on a singular plane.
 */
glm::dvec2 Project(const PlaneForm& plane, glm::dvec3 point) {
    const auto r   = point - plane.origin_;
    const auto a   = glm::dot(plane.du_, plane.du_);
    const auto b   = glm::dot(plane.du_, plane.dv_);
    const auto c   = glm::dot(plane.dv_, plane.dv_);
    const auto det = a * c - b * b;
    if (!(det > 0.)) {
        return glm::dvec2(std::numeric_limits<double>::quiet_NaN());
    }
    const auto g0 = glm::dot(plane.du_, r);
    const auto g1 = glm::dot(plane.dv_, r);
    return {(c * g0 - b * g1) / det, (a * g1 - b * g0) / det};
}

/**
 * @brief A private candidate, its forward and reverse numbering, and original face charts.
 */
struct PlanarWalk {
    /**
     * @brief Detached record and assembly-to-record slots.
     */
    BodyRecord                                record_;
    std::vector<std::optional<std::uint32_t>> faces_;
    std::vector<std::uint32_t>                edge_ids_, vertex_ids_;

    /**
     * @brief Output-to-assembly indices and the natural chart of each retained face.
     */
    std::vector<std::uint32_t>             edges_, vertices_;
    std::vector<bool>                      natural_out_;
    std::vector<std::array<glm::dvec2, 2>> domains_;
};

/**
 * @brief Visits a vertex exactly once in increasing edge parameter order.
 * @param walk Private candidate with vertex maps initialized.
 * @param source Original input slots.
 * @param id Vertex slot, already range checked.
 */
void Visit(PlanarWalk& walk, const BodyAssembly& source, std::uint32_t id) {
    auto& index = walk.vertex_ids_[id];
    if (index == UINT32_MAX) {
        index = static_cast<std::uint32_t>(walk.vertices_.size());
        walk.vertices_.push_back(id);
        walk.record_.shell_.vertices_.push_back(source.vertices_[id]);
        walk.record_.vertex_tolerances_.push_back(source.vertex_tolerances_[id]);
    }
}

/**
 * @brief Adds the first or second use of a shared segment, never a third.
 * @param walk Private canonical numbering and directed uses.
 * @param source Editable topology.
 * @param u Occurrence in outward order.
 * @param next Index of its successor.
 * @param uv Start in the outward chart.
 * @return False for a missing endpoint, a repeated direction or an invalid pairing.
 */
bool AddUse(
    PlanarWalk&         walk,
    const BodyAssembly& source,
    const AssemblyUse&  u,
    std::uint32_t       next,
    glm::dvec2          uv) {
    auto&      shell     = walk.record_.shell_;
    const auto endpoints = source.edges_[u.edge_].vertices_;
    auto&      edge      = walk.edge_ids_[u.edge_];
    if (edge == UINT32_MAX) {
        Visit(walk, source, endpoints.x);
        Visit(walk, source, endpoints.y);
        edge = static_cast<std::uint32_t>(walk.edges_.size());
        walk.edges_.push_back(u.edge_);
        shell.edges_.emplace_back(UINT32_MAX);
    }
    auto& pair = shell.edges_[edge];
    auto& own  = u.forward_ ? pair.x : pair.y;
    if (own != UINT32_MAX) {
        return false;
    }
    const auto twin = u.forward_ ? pair.y : pair.x;
    own             = static_cast<std::uint32_t>(shell.uses_.size());
    if (twin != UINT32_MAX) {
        shell.uses_[twin].twin_ = own;
    }
    const auto vertex = walk.vertex_ids_[u.forward_ ? endpoints.x : endpoints.y];
    const auto loop   = static_cast<std::uint32_t>(shell.loops_.size() - 1);
    shell.uses_.push_back({vertex, edge, loop, next, twin, uv});
    return true;
}

/**
 * @brief Keeps exact given trims and projects only new line endpoints.
 * @param walk Candidate receiving one loop.
 * @param source Input assembly.
 * @param face Face in its natural parameter frame.
 * @param ring Oriented exterior or hole boundary.
 * @param domain Low and high UV bounds to grow.
 * @return True for a closed directed ring with continuous endpoint parameters.
 */
bool AddLoop(
    PlanarWalk&                  walk,
    const BodyAssembly&          source,
    const AssemblyFace&          face,
    std::span<const AssemblyUse> ring,
    std::array<glm::dvec2, 2>&   domain) {
    auto& shell = walk.record_.shell_;
    if (ring.size() < 3 || ring.size() > UINT32_MAX - shell.uses_.size()) {
        return false;
    }
    const auto owner = static_cast<std::uint32_t>(shell.faces_.size() - 1);
    const auto first = static_cast<std::uint32_t>(shell.uses_.size());
    const auto count = static_cast<std::uint32_t>(ring.size());
    shell.loops_.push_back({owner, first, count});

    glm::dvec2 previous{}, start{};
    auto       last = source.Ends(ring.back());
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto& u    = ring[i];
        const auto  ends = source.Ends(u);
        if (!last || !ends || last->y != ends->x || ends->x >= source.vertices_.size() ||
            ends->y >= source.vertices_.size() || ends->x == ends->y) {
            return false;
        }
        auto       a = u.given_ ? (*u.given_)[u.forward_ ? 0 : 1]
                                : Project(face.plane_, source.vertices_[ends->x]);
        const auto b = u.given_ ? (*u.given_)[u.forward_ ? 1 : 0]
                                : Project(face.plane_, source.vertices_[ends->y]);
        if (!Finite(a) || !Finite(b) || (i > 0 && previous != a)) {
            return false;
        }
        if (i == 0) {
            start = a;
        }
        previous  = b;
        last      = ends;
        domain[0] = glm::min(domain[0], a);
        domain[1] = glm::max(domain[1], a);
        if (!face.natural_out_) {
            a.y = -a.y;
        }
        if (!AddUse(walk, source, u, first + (i + 1) % count, a)) {
            return false;
        }
    }
    return previous == start;
}

/**
 * @brief Grows kept parameter bounds and aligns the native chart with the outward normal.
 * @param walk Candidate receiving one face.
 * @param source Detached input.
 * @param face Live assembly face.
 * @return False for invalid topology, bounds or trims.
 */
bool AddFace(PlanarWalk& walk, const BodyAssembly& source, const AssemblyFace& face) {
    auto& shell = walk.record_.shell_;
    if (face.loops_.empty() || face.loops_.size() > UINT32_MAX - shell.loops_.size()) {
        return false;
    }
    auto plane = face.plane_;
    if (!face.natural_out_) {
        plane.dv_ = -plane.dv_;
    }
    const auto first = static_cast<std::uint32_t>(shell.loops_.size());
    shell.faces_.push_back({plane, first, static_cast<std::uint32_t>(face.loops_.size())});
    constexpr auto kMax   = std::numeric_limits<double>::max();
    auto           domain = face.domain_.value_or(std::array{glm::dvec2(kMax), glm::dvec2(-kMax)});
    if (!Finite(domain[0]) || !Finite(domain[1])) {
        return false;
    }
    for (const auto& ring : face.loops_) {
        if (!AddLoop(walk, source, face, ring, domain)) {
            return false;
        }
    }
    if (!(domain[0].x < domain[1].x && domain[0].y < domain[1].y)) {
        return false;
    }
    walk.natural_out_.push_back(face.natural_out_);
    walk.domains_.push_back(domain);
    return true;
}

}

/**
 * @brief Drops unreferenced slots, rejects open shells, and attaches checked source history.
 * @param assembly Input in stable assembly slot order.
 * @param from Optional source body.
 * @param faces Provenance in retained assembly face order.
 * @return Checked canonical shape and maps, or no value on failure.
 */
std::optional<AssembledBody> HeldKernel::Assemble(
    const BodyAssembly&                  assembly,
    const HeldBody*                      from,
    std::span<const AssemblyFaceHistory> faces) {
    if (WorkScope::Cancelled() || assembly.vertices_.size() != assembly.vertex_tolerances_.size() ||
        assembly.faces_.size() >= UINT32_MAX || assembly.vertices_.size() >= UINT32_MAX ||
        assembly.edges_.size() >= UINT32_MAX / 2 ||
        !(assembly.tolerance_ > 0. && assembly.tolerance_ <= 1.) || (!from && !faces.empty())) {
        return {};
    }
    PlanarWalk walk;
    walk.faces_.reserve(assembly.faces_.size());
    walk.edge_ids_.assign(assembly.edges_.size(), UINT32_MAX);
    walk.vertex_ids_.assign(assembly.vertices_.size(), UINT32_MAX);
    auto& shell = walk.record_.shell_;
    shell.uses_.reserve(assembly.edges_.size() * 2);
    shell.edges_.reserve(assembly.edges_.size());
    shell.faces_.reserve(assembly.faces_.size());
    for (const auto& face : assembly.faces_) {
        if (!face) {
            walk.faces_.emplace_back();
            continue;
        }
        walk.faces_.push_back(static_cast<std::uint32_t>(shell.faces_.size()));
        if (WorkScope::Cancelled() || !AddFace(walk, assembly, *face)) {
            return {};
        }
    }
    if (shell.faces_.empty() || shell.uses_.size() != 2 * shell.edges_.size() ||
        (from && faces.size() < shell.faces_.size())) {
        return {};
    }

    auto body = ImportPlanar(std::move(walk.record_));
    if (!body) {
        return {};
    }
    AssembledBody result{
        std::move(*body),
        std::move(walk.faces_),
        std::move(walk.edges_),
        std::move(walk.vertices_),
        std::move(walk.natural_out_),
        std::move(walk.domains_),
        {}};
    if (from) {
        result.history_ = Detail::TraceAssembly(assembly, *from, faces, result);
    }
    if (WorkScope::Cancelled()) {
        return {};
    }
    return result;
}

}
