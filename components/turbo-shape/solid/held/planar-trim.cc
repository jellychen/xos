/**
 * @file planar-trim.cc
 * @brief Extends straight boundaries and restores trimmed faces on their own supports.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "held-kernel.h"
#include "planar-edit.h"
#include "plane-boundary.h"
#include "solid/construct/sheet-boundary.h"
#include "solid/curve/closest.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Point = glm::dvec3;
using Index = std::uint32_t;
using Rim   = std::vector<std::pair<Index, bool>>;
using Cycle = Detail::PlaneLoops::Cycle;

/**
 * @brief Converts a positive homogeneous pole to a point.
 * @param p Weighted control point.
 * @return Euclidean position.
 */
Point Position(glm::dvec4 p) noexcept {
    return Point(p) / p.w;
}

/**
 * @brief Gives the reference reach for an edge or hole pick.
 * @param sheet Checked planar faces.
 * @return Maximum three-dimensional distance.
 */
double Reach(const PlanarSheet& sheet) noexcept {
    const auto& chart = sheet.Chart();
    return glm::distance(chart.low_, chart.high_) * .05 + 1.e-6;
}

/**
 * @brief Resolves picks with the reference 33 edge samples and first-encounter ties.
 * @param sheet A straight-edged planar sheet.
 * @param at Points in model space.
 * @param chosen Output flags in canonical edge order.
 * @return True if each point reached a boundary.
 */
bool Select(
    const PlanarSheet&          sheet,
    std::span<const Point>      at,
    std::vector<unsigned char>& chosen) {
    const auto ids   = sheet.Incidence().Edges().Ids();
    const auto reach = Reach(sheet);
    for (const auto p : at) {
        double      best     = std::numeric_limits<double>::infinity();
        std::size_t selected = ids.size();
        for (std::size_t i = 0; i < ids.size(); ++i) {
            const auto poles = sheet.Edges()[ids[i]].Controls();
            const auto a = Position(poles.front()), b = Position(poles.back());
            const auto low = glm::min(a, b), high = glm::max(a, b);
            if (glm::distance(p, glm::clamp(p, low, high)) > std::min(best, reach)) {
                continue;
            }
            for (unsigned k = 0; k <= 32; ++k) {
                const auto d = glm::distance(p, a + (b - a) * (double(k) / 32.));
                if (d < best) {
                    best     = d;
                    selected = i;
                }
            }
        }
        if (selected == ids.size() || best > reach) {
            return false;
        }
        chosen[selected] = 1;
    }
    return true;
}

/**
 * @brief Tests containment against a hole boundary away from its trace uncertainty.
 * @param ring Directed planar corners without a repeated endpoint.
 * @param p Projected target.
 * @param project Projects one directed use or reads a precomputed corner.
 * @return Whether a half-open ray crosses the ring an odd number of times.
 */
template <class Ring, class Project>
bool Inside(const Ring& ring, glm::dvec2 p, Project project) noexcept {
    bool inside = false;
    auto a      = project(ring.back());
    for (const auto& entry : ring) {
        const auto b = project(entry);
        if ((a.y > p.y) != (b.y > p.y) && p.x < a.x + (b.x - a.x) * (p.y - a.y) / (b.y - a.y)) {
            inside = !inside;
        }
        a = b;
    }
    return inside;
}

/**
 * @brief Matches points in holes or within pick reach of their exact spatial rims.
 * @param sheet Source geometry.
 * @param loops Exterior followed by hole rings.
 * @param points Requested removals.
 * @param remove Flags in loop order.
 * @return False on unresolved projection, missing hole or excessive pick count.
 */
bool PickHoles(
    const PlanarSheet&              sheet,
    std::span<const Topology::Loop> loops,
    std::span<const Point>          points,
    std::vector<unsigned char>&     remove) {
    if (points.empty()) {
        return true;
    }
    if (points.size() > 10000 || loops.size() < 2) {
        return false;
    }
    const auto&  chart    = sheet.Chart();
    const auto   ids      = sheet.Incidence().Edges().Ids();
    const auto   normal   = glm::cross(chart.frame_.du_, chart.frame_.dv_);
    const double reach    = Reach(sheet);
    const auto   edges    = sheet.Edges();
    const auto   holes    = loops.subspan(1);
    const auto   straight = [&](const auto& use) {
        return edges[ids[use.first]].Controls().size() == 2;
    };
    const auto corner = [&](const auto& use) {
        const auto poles = edges[ids[use.first]].Controls();
        return Detail::SheetPoint(chart, Position(use.second ? poles.front() : poles.back()));
    };
    std::vector<std::vector<glm::dvec2>> rings;
    /*
     * One polygon pick needs neither a chord table nor a copy of the directed uses.
     */
    if (points.size() != 1 || !std::ranges::all_of(holes, [&](const auto& loop) {
            return std::ranges::all_of(std::get<0>(loop), straight);
        })) {
        std::vector<Cycle> cycles(holes.size());
        for (std::size_t i = 0; i < holes.size(); ++i) {
            const auto& rim = std::get<0>(holes[i]);
            cycles[i].reserve(rim.size());
            for (const auto& [edge, forward] : rim) {
                cycles[i].emplace_back(ids[edge], forward);
            }
        }
        double error = 0.;
        if (!Detail::SheetBoundary(edges, chart, cycles, reach / 128., rings, error)) {
            return false;
        }
    }
    for (const auto p : points) {
        const auto height = std::abs(glm::dot(p - chart.frame_.origin_, normal));
        if (!(height <= reach)) {
            return false;
        }
        const auto  uv   = Detail::SheetPoint(chart, p);
        std::size_t best = 0;
        for (std::size_t i = 0; i < holes.size(); ++i) {
            if (rings.empty() ? Inside(std::get<0>(holes[i]), uv, corner)
                              : Inside(rings[i], uv, [](glm::dvec2 v) { return v; })) {
                best = i + 1;
                break;
            }
        }
        if (best) {
            remove[best] = 1;
            continue;
        }
        double closest = reach;
        for (std::size_t i = 0; i < holes.size(); ++i) {
            for (const auto& use : std::get<0>(holes[i])) {
                const auto result = ClosestPoint(edges[ids[use.first]], p);
                if (!result) {
                    return false;
                }
                if (result->distance_ < closest || (!best && result->distance_ == closest)) {
                    closest = result->distance_;
                    best    = i + 1;
                }
            }
        }
        if (!best) {
            return false;
        }
        remove[best] = 1;
    }
    return true;
}

/**
 * @brief Restores the analytic face's parameter span when extrema are certified at endpoints.
 * @param sheet Original chart and geometry.
 * @param face Selected face.
 * @param rim Oriented outer ring.
 * @param edit Candidate to receive the four new boundaries.
 * @return False if the control hull cannot certify the endpoint box.
 */
bool RestoreRim(const PlanarSheet& sheet, Index face, const Rim& rim, Detail::PlanarEdit& edit) {
    glm::dvec2 low(0.), high(1.);
    if (!edit.natural_domain_) {
        const auto trims = sheet.Trims(face).first(rim.size());
        low              = glm::dvec2(std::numeric_limits<double>::max());
        high             = -low;
        for (const auto& trim : trims) {
            const auto poles = trim.Controls();
            for (const auto p : {poles.front(), poles.back()}) {
                const auto uv = glm::dvec2(p) / p.z;
                low           = glm::min(low, uv);
                high          = glm::max(high, uv);
            }
        }
        for (const auto& trim : trims) {
            for (const auto p : trim.Controls()) {
                const auto uv = glm::dvec2(p) / p.z;
                if (glm::clamp(uv, low, high) != uv) {
                    return false;
                }
            }
        }
    }
    const auto& frame = edit.chart_.frame_;
    const auto  point = [&](double u, double v) {
        return frame.origin_ + u * frame.du_ * edit.chart_.scale_.x +
               v * frame.dv_ * edit.chart_.scale_.y;
    };
    const auto a = point(low.x, low.y), b = point(high.x, low.y);
    const auto c = point(high.x, high.y), d = point(low.x, high.y);
    const auto box = Detail::PlaneBoundary(a, b, c, d);
    for (Index i = 0; i < 4; ++i) {
        if (!edit.Line(box[i], box[(i + 1) % 4], {face, PlanarHistory::generated_, 0})) {
            return false;
        }
    }
    return true;
}
}

/**
 * @brief Detaches inner loops of an isolated face while retaining its exact UV curves.
 * @param sheet Single bounded source face with no other islands.
 * @param remove Inner loops to discard in original order.
 * @param history Optional output-to-input ids.
 * @return The same support with compacted incidence and original endpoint ownership.
 */
std::optional<PlanarSheet> Detail::PlanarEdit::RemoveHoles(
    const PlanarSheet&             sheet,
    std::span<const unsigned char> remove,
    PlanarHistory*                 history) {
    const auto& top   = sheet.Incidence();
    const auto  loops = top.FaceLoops(0);
    if (top.Faces().Ids().size() != 1 || !loops || loops->empty() ||
        loops->size() != remove.size()) {
        return {};
    }
    const auto         ids      = top.Edges().Ids();
    const auto         vertices = top.Vertices().Ids();
    std::vector<Index> remap(ids.size(), PlanarHistory::generated_);
    std::size_t        kept = 0;
    for (std::size_t i = 0; i < loops->size(); ++i) {
        if (!i || !remove[i]) {
            for (const auto& use : std::get<0>((*loops)[i])) {
                remap[ids[use.first]] = 0;
                ++kept;
            }
        }
    }
    PlanarSheet result;
    result.chart_          = sheet.chart_;
    result.corners_        = sheet.corners_;
    result.natural_domain_ = sheet.natural_domain_;
    result.residual_       = sheet.residual_;
    result.edges_.reserve(kept);
    for (Index i = 0; i < remap.size(); ++i) {
        if (remap[i] != PlanarHistory::generated_) {
            remap[i] = Index(result.edges_.size());
            result.edges_.push_back(sheet.edges_[i]);
        }
    }
    HeldTopology input;
    input.regions_.emplace_back().shells_.emplace_back(
        FaceShell<HeldTopology::Id>{{{0, true}}, {}});
    input.edges_.resize(kept);
    auto& rings = input.faces_.emplace_back().second;
    auto& trims = result.trims_.emplace_back();
    trims.reserve(kept);
    rings.reserve(loops->size());
    PlanarHistory step;
    if (history) {
        step.faces_.push_back(0);
        step.edges_.reserve(kept);
    }
    const auto endpoint = [&](Index vertex) {
        const auto old = vertices[vertex];
        return 2 * HeldTopology::Id(remap[old / 2]) + old % 2;
    };
    std::size_t first = 0;
    for (std::size_t i = 0; i < loops->size(); ++i) {
        const auto& rim = std::get<0>((*loops)[i]);
        if (!i || !remove[i]) {
            PlaneLoops::Cycle retained;
            retained.reserve(rim.size());
            for (const auto& [edge, forward] : rim) {
                const auto pair  = *top.EdgeVertices(edge);
                const auto id    = remap[ids[edge]];
                input.edges_[id] = {
                    id, {endpoint(pair[0]), endpoint(pair[1])}
                };
                retained.emplace_back(id, forward);
                if (history) {
                    step.edges_.push_back(edge);
                }
            }
            rings.emplace_back(std::move(retained));
            const auto original = sheet.Trims(0).subspan(first, rim.size());
            trims.insert(trims.end(), original.begin(), original.end());
        }
        first += rim.size();
    }
    auto topology = Topology::Canonical(input);
    if (!topology || !topology->CheckStructure() || topology->LoopPlaces() != kept) {
        return {};
    }
    result.topology_ = std::move(*topology);
    if (history) {
        *history = std::move(step);
    }
    return result;
}

/**
 * @brief Moves chosen straight edges of a single planar rim outward on its original support.
 * @param sheet A single planar face without holes.
 * @param at Model-space points picking the edges.
 * @param distance Positive extension in model units.
 * @param history Optional ancestry updated only after the entire rim passes inspection.
 * @return Independent sheet or no value if the extension collapses or crosses a boundary.
 */
std::optional<PlanarSheet> HeldKernel::ExtendEdges(
    const PlanarSheet&          sheet,
    std::span<const glm::dvec3> at,
    double                      distance,
    PlanarHistory*              history) {
    const auto& top   = sheet.Incidence();
    const auto  loops = top.FaceLoops(0);
    if (!loops || loops->size() != 1 || top.Faces().Ids().size() != 1 || at.empty() ||
        !(distance > 0. && std::isfinite(distance))) {
        return {};
    }
    const auto  ids   = top.Edges().Ids();
    const auto& rim   = std::get<0>(loops->front());
    const auto  count = rim.size();
    if (count < 3 || !std::ranges::all_of(
                         sheet.Edges(),
                         [](const Curve& edge) {
                             const auto poles = edge.Controls();
                             return poles.size() == 2 && poles.front().w == poles.back().w;
                         })) {
        return {};
    }
    std::vector<unsigned char> chosen(ids.size());
    if (!Select(sheet, at, chosen)) {
        return {};
    }
    const auto&                          frame  = sheet.Chart().frame_;
    const auto                           normal = glm::normalize(glm::cross(frame.du_, frame.dv_));
    std::vector<std::pair<Point, Point>> lines;
    lines.reserve(count);
    for (const auto& [edge, forward] : rim) {
        const auto poles     = sheet.Edges()[ids[edge]].Controls();
        const auto a         = Position(forward ? poles.front() : poles.back());
        const auto b         = Position(forward ? poles.back() : poles.front());
        const auto direction = (b - a) / glm::length(b - a);
        lines.emplace_back(
            chosen[edge] ? a + glm::cross(direction, normal) * distance : a, direction);
    }
    std::vector<Point> corners;
    corners.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto& [p, d] = lines[(i + count - 1) % count];
        const auto& [q, e] = lines[i];
        const auto c       = glm::cross(d, e);
        const auto square  = glm::dot(c, c);
        if (square < 1.e-24 && glm::length(glm::cross(q - p, d)) > ZoneTolerance()) {
            return {};
        }
        corners.push_back(
            square < 1.e-24 ? q : p + d * (glm::dot(glm::cross(q - p, e), c) / square));
    }
    Detail::PlanarEdit edit(sheet);
    edit.natural_domain_ = false;
    edit.edges_.reserve(count);
    edit.origins_.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto a = corners[i], b = corners[(i + 1) % count];
        if (!(glm::dot(b - a, lines[i].second) > 0.) || !edit.Line(a, b, {0, rim[i].first, 0})) {
            return {};
        }
    }
    return std::move(edit).Finish(1, history);
}

/**
 * @brief Restores selected holes and optionally the parameter rectangle on a planar sheet.
 * @param sheet Original sheet, possibly containing other islands.
 * @param face Local face index.
 * @param holes Omit to remove all holes or pass picks within or near their rims.
 * @param outer Replace the exterior by its parameter box.
 * @param inPlace Retain the other faces if the restored material remains disjoint.
 * @param history Optional ancestry written after validation.
 * @return Edited sheet or no value if any pick, trim or nesting is invalid.
 */
std::optional<PlanarSheet> HeldKernel::Untrim(
    const PlanarSheet&                         sheet,
    std::size_t                                face,
    std::optional<std::span<const glm::dvec3>> holes,
    bool                                       outer,
    bool                                       inPlace,
    PlanarHistory*                             history) {
    const auto& top   = sheet.Incidence();
    const auto  loops = top.FaceLoops(face);
    if (!loops || (!outer && (holes ? holes->empty() : loops->size() == 1))) {
        return {};
    }
    std::vector<unsigned char> remove(loops->size(), !holes);
    if (holes && !PickHoles(sheet, *loops, *holes, remove)) {
        return {};
    }
    if (!outer && top.Faces().Ids().size() == 1) {
        return Detail::PlanarEdit::RemoveHoles(sheet, remove, history);
    }
    Detail::PlanarEdit edit(sheet);
    if (outer) {
        if (!RestoreRim(sheet, Index(face), std::get<0>(loops->front()), edit)) {
            return {};
        }
    } else if (!edit.Copy(sheet, Index(face), 0)) {
        return {};
    }
    for (Index i = 1; i < loops->size(); ++i) {
        if (!remove[i] && !edit.Copy(sheet, Index(face), i)) {
            return {};
        }
    }
    if (inPlace) {
        for (Index f = 0; f < top.Faces().Ids().size(); ++f) {
            if (f == face) {
                continue;
            }
            const auto other = *top.FaceLoops(f);
            for (Index j = 0; j < other.size(); ++j) {
                if (!edit.Copy(sheet, f, j)) {
                    return {};
                }
            }
        }
    }
    return std::move(edit).Finish(inPlace ? top.Faces().Ids().size() : 1, history);
}

/**
 * @brief Copies an untrimmed planar face from a held solid or a face selection.
 * @param body Source solid or selected sheet.
 * @param face Local face number.
 * @param holes Omit for all holes, or pick the individual holes to remove.
 * @param outer Restore the outer boundary to its original parameter span.
 * @param history Optional input face and edge numbers on success.
 * @return Independent planar sheet or no value for unsupported geometry or invalid picks.
 */
std::optional<PlanarSheet> HeldKernel::Untrim(
    SheetView                                  body,
    std::size_t                                face,
    std::optional<std::span<const glm::dvec3>> holes,
    bool                                       outer,
    PlanarHistory*                             history) {
    PlanarHistory source, step;
    const auto    copy =
        OffsetSurface(body, std::span(&face, 1), 0., ZoneTolerance(), history ? &source : nullptr);
    if (!copy) {
        return {};
    }
    auto result = Untrim(*copy, 0, holes, outer, false, history ? &step : nullptr);
    if (result && history) {
        step.faces_.front() = Index(face);
        for (auto& id : step.edges_) {
            if (id != PlanarHistory::generated_) {
                id = source.edges_[id];
            }
        }
        *history = std::move(step);
    }
    return result;
}

}
