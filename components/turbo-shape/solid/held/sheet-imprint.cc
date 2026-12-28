/**
 * @file sheet-imprint.cc
 * @brief Computes common line intervals and reconnects faces across incomplete cuts.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "sheet-imprint.h"
#include "solid/curve/plane-section.h"
#include "solid/runtime/work-scope.h"
#include "solid/split/plane-cut.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point          = glm::dvec3;
using Index          = std::uint32_t;
using Interval       = std::pair<double, double>;
constexpr auto kNone = std::numeric_limits<Index>::max();

/**
 * @brief Reads oriented spatial endpoints without fitting a new plane or sampling splines.
 * @param sheet Immutable face and its trim curves.
 * @param boundary Empty workspace receiving open edge uses in ring order.
 * @return True for a single straight-edged face.
 */
[[nodiscard]] bool ReadFace(const PlanarSheet& sheet, Boundary& boundary) {
    const auto& top   = sheet.Incidence();
    const auto  loops = top.FaceLoops(0);
    const auto  ids   = top.Edges().Ids();
    if (!loops || loops->empty() || top.Faces().Ids().size() != 1 || ids.size() > kNone / 2) {
        return false;
    }
    boundary.vertices_.reserve(ids.size());
    boundary.edges_.reserve(ids.size());
    boundary.uses_.reserve(ids.size());
    boundary.faces_.push_back({sheet.Chart().frame_, 0, Index(loops->size())});
    for (Index i = 0; i < loops->size(); ++i) {
        const auto& rim   = std::get<0>((*loops)[i]);
        const auto  first = Index(boundary.vertices_.size());
        boundary.loops_.push_back({0, first, Index(rim.size())});
        for (const auto& [edge, forward] : rim) {
            const auto poles = sheet.Edges()[ids[edge]].Controls();
            if (poles.size() != 2 || poles.front().w != poles.back().w) {
                return false;
            }
            const auto vertex = top.EdgeVertices(edge).value()[forward ? 0 : 1];
            const auto v      = Index(boundary.vertices_.size());
            boundary.vertices_.push_back(*sheet.VertexPoint(vertex));
            boundary.edges_.emplace_back(v, kNone);
            boundary.uses_.push_back({v, v, i, v + 1, kNone, {}});
        }
        boundary.uses_.back().next_ = first;
    }
    return true;
}

/**
 * @brief Intersects the cutter's material with the target plane in line coordinates.
 * @param tool Oriented rings including every hole.
 * @param plane Target support.
 * @param line Unit direction along the intersection.
 * @param spans Empty workspace receiving disjoint closed intervals.
 * @return False on nonfinite input or unpaired crossings.
 */
[[nodiscard]] bool ToolIntervals(
    const Boundary&        tool,
    const PlaneForm&       plane,
    Point                  line,
    std::vector<Interval>& spans) {
    const auto          normal = glm::cross(plane.du_, plane.dv_);
    std::vector<double> ends;
    ends.reserve(tool.vertices_.size());
    for (const auto& edge : tool.uses_) {
        const auto   a = tool.vertices_[edge.vertex_] - plane.origin_;
        const auto   b = tool.vertices_[edge.next_] - plane.origin_;
        const double x = glm::dot(normal, a), y = glm::dot(normal, b);
        const double u = glm::dot(line, a), v = glm::dot(line, b);
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(u) || !std::isfinite(v)) {
            return false;
        }
        /*
         * Count a vertex once on a crossing and twice at a local extremum.
         * An edge on the line can itself be the bounded cutting edge.
         */
        if (std::abs(x) <= ZoneTolerance() && std::abs(y) <= ZoneTolerance()) {
            spans.emplace_back(std::min(u, v), std::max(u, v));
        }
        if ((x < 0.) != (y < 0.)) {
            const double t = std::abs(x) < std::abs(y) ? u + (v - u) * (x / (x - y))
                                                       : v + (u - v) * (y / (y - x));
            if (!std::isfinite(t)) {
                return false;
            }
            ends.push_back(t);
        }
    }
    if (ends.size() % 2) {
        return false;
    }
    std::sort(ends.begin(), ends.end());
    for (std::size_t i = 0; i < ends.size(); i += 2) {
        spans.emplace_back(ends[i], ends[i + 1]);
    }
    std::sort(spans.begin(), spans.end());
    std::size_t count = 0;
    for (const auto& span : spans) {
        if (count && span.first <= spans[count - 1].second + ZoneTolerance()) {
            spans[count - 1].second = std::max(spans[count - 1].second, span.second);
        } else if (span.second > span.first) {
            spans[count++] = span;
        }
    }
    spans.resize(count);
    return true;
}

/**
 * @brief Walks all oriented edges once without combining the exterior with any holes.
 * @param face Region with its own loops.
 * @param visit Receives the ordered vertex pair of each edge.
 */
void VisitEdges(const PlanarFace& face, auto&& visit) {
    for (std::size_t j = 0; j <= face.holes_.size(); ++j) {
        const auto& ring = j ? face.holes_[j - 1] : face.outer_;
        for (std::size_t i = 0; i < ring.size(); ++i) {
            visit(ring[i], ring[i + 1 == ring.size() ? 0 : i + 1]);
        }
    }
}

/**
 * @brief Resolves the lowest connected face id with path compression.
 * @param parent Region labels in clipped face order.
 * @param id One face id.
 * @return Current region representative.
 */
[[nodiscard]] Index Root(std::vector<Index>& parent, Index id) {
    while (parent[id] != id) {
        parent[id] = parent[parent[id]];
        id         = parent[id];
    }
    return id;
}

/**
 * @brief Rejoins adjacent half-plane fragments whenever the cutter does not cover their seam.
 * @param cut Shared vertex coordinates and distances to the cutter.
 * @param plane Support of the target face.
 * @param line Unit intersection direction.
 * @param spans Material intervals on the finite cutter.
 * @param firstFront Start of the second half of the clip.
 * @param contours Cycle workspace with one slot per vertex.
 * @param faces Back then front fragments, replaced with the actual connected regions.
 * @return False for branching incidence or an unresolved boundary.
 */
[[nodiscard]] bool Reconnect(
    const PlaneCut&           cut,
    const PlaneForm&          plane,
    Point                     line,
    std::span<const Interval> spans,
    Index                     firstFront,
    Contours&                 contours,
    std::vector<PlanarFace>&  faces) {
    /*
     * On either side of the line there is at most one outgoing use per vertex.
     * Only reversed pairs belong to the imprint. Collinear original rims stay open.
     */
    std::vector<glm::uvec2> partner(cut.points_.size(), {kNone, kNone});
    for (Index i = 0; i < firstFront; ++i) {
        VisitEdges(faces[i], [&](Index a, Index b) {
            if (cut.distances_[a] == 0. && cut.distances_[b] == 0.) {
                partner[a] = {b, i};
            }
        });
    }
    std::vector<Index> parent(faces.size());
    std::iota(parent.begin(), parent.end(), 0u);
    std::vector<Index> common(cut.points_.size(), kNone);
    bool               joined = false;
    for (Index i = firstFront; i < faces.size(); ++i) {
        VisitEdges(faces[i], [&](Index a, Index b) {
            auto& other = partner[b];
            if (other.x != a) {
                return;
            }
            const double u    = glm::dot(cut.points_[a] - plane.origin_, line);
            const double v    = glm::dot(cut.points_[b] - plane.origin_, line);
            const auto   span = std::lower_bound(
                spans.begin(),
                spans.end(),
                std::min(u, v) - ZoneTolerance(),
                [](const Interval& range, double t) { return range.second < t; });
            if (span == spans.end() || span->first > std::min(u, v) + ZoneTolerance() ||
                span->second < std::max(u, v) - ZoneTolerance()) {
                const auto p = Root(parent, other.y), q = Root(parent, i);
                parent[std::max(p, q)] = std::min(p, q);
                joined                 = true;
            } else {
                common[b] = a;
            }
        });
    }
    /*
     * Reconstruct only when some unbounded intervals need to be removed.
     * If a path around a hole connects the two sides, discard its dangling slit too.
     */
    if (joined) {
        std::vector<std::vector<glm::uvec2>> arcs(faces.size());
        std::vector<Index>                   opposite(cut.points_.size(), kNone);
        std::vector<unsigned char>           redundant(cut.points_.size());
        for (Index i = firstFront; i < faces.size(); ++i) {
            VisitEdges(faces[i], [&](Index a, Index b) {
                if (partner[b].x == a && Root(parent, partner[b].y) == Root(parent, i)) {
                    opposite[b]  = a;
                    common[b]    = kNone;
                    redundant[a] = redundant[b] = 1;
                }
            });
        }
        for (Index i = 0; i < faces.size(); ++i) {
            auto& edges = arcs[Root(parent, i)];
            VisitEdges(faces[i], [&](Index a, Index b) {
                if (opposite[a] != b && opposite[b] != a) {
                    edges.emplace_back(a, b);
                }
            });
        }
        faces.clear();
        for (const auto& edges : arcs) {
            if (!edges.empty() && !contours.Trace(edges, plane, {}, faces)) {
                return false;
            }
        }
        if (faces.size() < 2) {
            faces.clear();
            return true;
        }
        for (auto& face : faces) {
            for (std::size_t j = 0; j <= face.holes_.size(); ++j) {
                auto& ring = j ? face.holes_[j - 1] : face.outer_;
                std::erase_if(
                    ring, [&](Index v) { return v >= cut.crossing_.size() && redundant[v]; });
                if (ring.size() < 3) {
                    return false;
                }
            }
        }
    }
    /*
     * The imprint visits successive common edges along the oriented
     * intersection. Each new edge becomes the start of its incident loops.
     */
    for (auto& face : faces) {
        auto&       ring  = face.outer_;
        std::size_t start = ring.size();
        double      last  = -std::numeric_limits<double>::infinity();
        for (std::size_t i = 0; i < ring.size(); ++i) {
            const auto a = ring[i], b = ring[(i + 1) % ring.size()];
            if (common[a] == b || common[b] == a) {
                const auto t = glm::dot(cut.points_[a] - plane.origin_, line);
                if (t > last) {
                    last  = t;
                    start = i;
                }
            }
        }
        if (start == ring.size()) {
            return false;
        }
        std::rotate(ring.begin(), ring.begin() + start, ring.end());
    }
    if (faces.size() > 2) {
        std::sort(faces.begin(), faces.end(), [&](const PlanarFace& left, const PlanarFace& right) {
            const auto& a     = left.outer_;
            const auto& b     = right.outer_;
            const bool  backA = common[a[0]] == a[1], backB = common[b[0]] == b[1];
            if (backA != backB) {
                return backA;
            }
            return glm::dot(cut.points_[a[0]] - plane.origin_, line) <
                   glm::dot(cut.points_[b[0]] - plane.origin_, line);
        });
    }
    return true;
}
}

/**
 * @brief Partitions the target only along complete common edges of the bounded faces.
 * @param body Single planar polygon with optional holes.
 * @param sheet Independent finite planar polygon.
 * @return Validated component boundaries, or no value for an unsafe or unsupported cut.
 */
std::optional<SheetImprint> ImprintSheet(const PlanarSheet& body, const PlanarSheet& sheet) {
    Boundary target, tool;
    if (&body == &sheet || WorkScope::Cancelled() || !ReadFace(body, target) ||
        !ReadFace(sheet, tool)) {
        return {};
    }
    const auto&  plane  = body.Chart().frame_;
    const auto&  other  = sheet.Chart().frame_;
    const auto   normal = glm::cross(plane.du_, plane.dv_);
    const auto   axis   = glm::cross(normal, glm::cross(other.du_, other.dv_));
    const double length = glm::length(axis);
    if (!(length > 1.e-12)) {
        if (std::abs(glm::dot(other.origin_ - plane.origin_, normal)) <= ZoneTolerance()) {
            return {};
        }
        return SheetImprint{};
    }
    PlaneCut cut;
    if (!cut.Prepare(target, other)) {
        if (cut.missed_) {
            return SheetImprint{};
        }
        return {};
    }
    const auto            line = axis / length;
    std::vector<Interval> spans;
    if (!ToolIntervals(tool, plane, line, spans)) {
        return {};
    }
    if (spans.empty()) {
        return SheetImprint{};
    }
    Contours                contours(cut.points_);
    std::vector<PlanarFace> back, front;
    if (!cut.Clip(target, target.uses_, plane, contours, back, front)) {
        return {};
    }
    const auto firstFront = Index(back.size());
    back.reserve(back.size() + front.size());
    for (auto& face : front) {
        back.push_back(std::move(face));
    }
    if (!Reconnect(cut, plane, line, spans, firstFront, contours, back) || WorkScope::Cancelled()) {
        return {};
    }
    return SheetImprint{std::move(cut.points_), std::move(back)};
}

}
