/**
 * @file planar-stitch.cc
 * @brief Pairs split edges and orients a single planar shell before publication.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "planar-stitch.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

namespace {
using Index             = std::uint32_t;
using Arc               = std::pair<Index, bool>;
using Links             = std::vector<std::vector<Arc>>;
constexpr auto kMaxUses = PlanarStitch::kMaxUses;

/**
 * @brief Collects oriented loops without copying unrelated faces from the source.
 * @param work Independent candidate.
 * @param sheet Source face selection.
 * @param remaining Unallocated corner budget.
 * @return True for a supported nonempty selection within capacity.
 */
bool Append(PlanarStitch& work, const HeldSheet& sheet, std::size_t& remaining) {
    const auto& topology = sheet.Incidence();
    const auto& body     = sheet.Source().Native();
    const auto  ids      = topology.Faces().Ids();
    const auto  vertices = topology.Vertices().Ids();
    if (!body || ids.empty() || vertices.size() > kMaxUses - work.points_.size() ||
        ids.size() > kMaxUses / 3 - work.faces_.size()) {
        return false;
    }
    const auto& shell = body.Shell();
    if (shell.geometry_) {
        return false;
    }

    /*
     * Copy vertices on first encounter along the source face loops. The
     * closing edge enters the first corner. Its start is visited first.
     */
    std::vector<Index> local(vertices.size(), UINT32_MAX);
    for (const auto face : ids) {
        for (const auto& loop : body.FaceLoops(face)) {
            for (Index j = 0; j < loop.size_; ++j) {
                const auto id    = shell.uses_[loop.first_ + (j ? j - 1 : loop.size_ - 1)].vertex_;
                auto&      index = local[*topology.Vertices().Index(id)];
                if (index != UINT32_MAX) {
                    continue;
                }
                index = Index(work.points_.size());
                work.points_.push_back(shell.vertices_[id]);
                if (shell.seams_ && !shell.seams_->Radii().empty()) {
                    work.radii_.resize(work.points_.size(), ZoneTolerance());
                    work.radii_.back() = shell.seams_->Radii()[id];
                }
            }
        }
    }
    for (Index i = 0; i < ids.size(); ++i) {
        auto& face     = work.faces_.emplace_back();
        face.plane_    = shell.faces_[ids[i]].plane_;
        face.reversed_ = *sheet.Reversed(i);

        /*
         * Projecting a translated trim back to a unit frame can lose bits
         * even when the original parameters reproduce its corner exactly.
         */
        const auto&      plane = *face.plane_;
        const glm::dvec2 scale(glm::length(plane.du_), glm::length(plane.dv_));
        const auto       u      = plane.du_ / scale.x;
        const auto       normal = glm::cross(plane.du_, plane.dv_);
        const auto       v      = glm::cross(normal / glm::length(normal), u);
        for (const auto& loop : body.FaceLoops(ids[i])) {
            if (loop.size_ > remaining) {
                return false;
            }
            remaining -= loop.size_;
            auto& ring = face.outer_.empty() ? face.outer_ : face.holes_.emplace_back();
            ring.reserve(loop.size_);
            for (Index j = 0; j < loop.size_; ++j) {
                const auto vertex = shell.uses_[loop.first_ + j].vertex_;
                ring.push_back(local[*topology.Vertices().Index(vertex)]);
                const auto key   = (std::uint64_t(work.faces_.size() - 1) << 32) | ring.back();
                auto       point = shell.vertices_[vertex];
                if (shell.seams_ && !shell.seams_->Corners().empty()) {
                    const auto& use = shell.uses_[loop.first_ + j];
                    if (const auto* span = shell.seams_->Span(shell.edges_[use.edge_])) {
                        const auto next =
                            local[*topology.Vertices().Index(shell.uses_[use.next_].vertex_)];
                        work.lines_.emplace(
                            std::pair{
                                Index(work.faces_.size() - 1),
                                PlanarStitch::Key(ring.back(), next)},
                            *span);
                    }
                    point = shell.seams_->Corners()[loop.first_ + j];
                    if (point != shell.vertices_[vertex]) {
                        work.displaced_.emplace(key, point);
                    }
                }
                const auto d  = point - plane.origin_;
                const auto uv = shell.uses_[loop.first_ + j].uv_ * scale;
                if (uv != glm::dvec2(glm::dot(d, u), glm::dot(d, v)) &&
                    plane.origin_ + uv.x * u + uv.y * v == point) {
                    work.parameters_.emplace(key, uv);
                }
            }
            if (face.reversed_) {
                std::ranges::reverse(ring);
            }
        }
    }
    return true;
}

}

/**
 * @brief Identifies an undirected edge by the ordered pair of its endpoints.
 * @param a First corner.
 * @param b Next corner.
 * @return Packed key.
 */
std::uint64_t PlanarStitch::Key(Index a, Index b) noexcept {
    return (std::uint64_t(std::min(a, b)) << 32) | std::max(a, b);
}

namespace {

/**
 * @brief Pairs edge uses, records orientation constraints and counts free edges.
 * @param work Candidate loops and vertex degrees.
 * @param links Face adjacency with a relative flip bit.
 * @return Number of free edges or no value for a malformed incidence.
 */
std::optional<std::size_t> PairEdges(PlanarStitch& work, Links& links) {
    auto& edges = work.edges_;
    edges.clear();
    edges.reserve(work.points_.size() * 2);
    links.clear();
    links.resize(work.faces_.size());
    work.degree_.assign(work.points_.size(), 0);
    work.paired_.assign(work.points_.size(), 0);
    std::size_t count = 0;
    for (Index i = 0; i < work.faces_.size(); ++i) {
        const auto& face = work.faces_[i];
        for (std::size_t h = 0; h <= face.holes_.size(); ++h) {
            const auto& ring = h ? face.holes_[h - 1] : face.outer_;
            if (ring.size() < 3 || ring.size() > kMaxUses - count) {
                return {};
            }
            count += ring.size();
            auto a = ring.back();
            for (const auto b : ring) {
                if (a == b) {
                    return {};
                }
                auto [it, first] = edges.try_emplace(PlanarStitch::Key(a, b), i, a < b);
                if (first) {
                    ++work.degree_[a];
                    ++work.degree_[b];
                } else {
                    auto& [other, sense] = it->second;
                    if (other == i || other == UINT32_MAX) {
                        return {};
                    }
                    ++work.paired_[a];
                    ++work.paired_[b];
                    const bool toggle = sense == (a < b);
                    links[i].emplace_back(other, toggle);
                    links[other].emplace_back(i, toggle);
                    other = UINT32_MAX;
                }
                a = b;
            }
        }
    }
    std::vector<unsigned char> boundary(work.points_.size());
    for (const auto& [key, arc] : edges) {
        if (arc.first != UINT32_MAX) {
            boundary[Index(key >> 32)] = boundary[Index(key)] = 1;
        }
    }
    for (std::size_t i = 0; i < boundary.size(); ++i) {
        if (!boundary[i]) {
            work.degree_[i] = 0;
        }
    }
    return edges.size() * 2 - count;
}

/**
 * @brief Reverses every trim loop and the support normal together.
 * @param face Planar patch to turn.
 */
void Turn(PlanarFace& face) {
    std::ranges::reverse(face.outer_);
    for (auto& hole : face.holes_) {
        std::ranges::reverse(hole);
    }
    face.reversed_ = !face.reversed_;
}

/**
 * @brief Unifies adjacent face senses and chooses the positive material side.
 * @param work Closed assembly with all edge pairs checked.
 * @param links Paired adjacency.
 * @return True for a connected orientable shell with nonzero signed volume.
 */
bool Orient(PlanarStitch& work, const Links& links) {
    std::vector<signed char> flip(links.size(), -1);
    std::vector<Index>       queue{0};
    flip[0] = 0;
    for (std::size_t j = 0; j < queue.size(); ++j) {
        const auto i = queue[j];
        for (const auto& [other, toggle] : links[i]) {
            const bool sense = bool(flip[i]) != toggle;
            if (flip[other] < 0) {
                queue.push_back(other);
                flip[other] = sense;
            } else if (flip[other] != sense) {
                return false;
            }
        }
    }
    if (queue.size() != links.size()) {
        return false;
    }

    const auto& p      = work.points_;
    double      volume = 0.;
    for (Index i = 0; i < work.faces_.size(); ++i) {
        auto& face = work.faces_[i];
        if (flip[i]) {
            Turn(face);
        }
        for (std::size_t h = 0; h <= face.holes_.size(); ++h) {
            const auto& ring = h ? face.holes_[h - 1] : face.outer_;
            const auto  a    = p[ring.front()] - p.front();
            for (std::size_t j = 2; j < ring.size(); ++j) {
                volume +=
                    glm::dot(a, glm::cross(p[ring[j - 1]] - p.front(), p[ring[j]] - p.front()));
            }
        }
    }
    if (volume < 0.) {
        for (auto& face : work.faces_) {
            Turn(face);
        }
    }
    const bool turned =
        std::ranges::any_of(flip, [&](auto direction) { return bool(direction) != (volume < 0.); });
    if (turned && (!work.parameters_.empty() || !work.displaced_.empty())) {
        work.turned_.reserve(flip.size());
        for (auto direction : flip) {
            work.turned_.push_back(bool(direction) != (volume < 0.));
        }
    }
    return volume != 0. && std::isfinite(volume);
}
}

/**
 * @brief Constructs one checked solid from independently owned planar sheets.
 * @param sheets Disjoint face selections.
 * @param tolerance Stitch distance or a nonpositive value for the native default.
 * @return Closed connected shell or invalid body.
 */
Body StitchPlanes(std::span<const HeldSheet> sheets, double tolerance) {
    PlanarStitch work;
    if (sheets.empty() || !std::isfinite(tolerance)) {
        return {};
    }
    auto remaining = kMaxUses;
    for (const auto& sheet : sheets) {
        if (!Append(work, sheet, remaining)) {
            return {};
        }
    }

    work.radii_.resize(work.points_.size(), ZoneTolerance());
    Links        links;
    auto         openEdges = PairEdges(work, links);
    const double first     = tolerance > 0. ? tolerance : 2. * ZoneTolerance();
    for (double distance : {first, first * (tolerance > 0. ? 10. : 20.)}) {
        if (!openEdges || !*openEdges) {
            break;
        }
        if (!std::isfinite(distance) || !work.Weld(distance)) {
            return {};
        }
        openEdges = PairEdges(work, links);
    }
    if (!openEdges || *openEdges || !Orient(work, links)) {
        return {};
    }
    return work.Finish();
}

}
