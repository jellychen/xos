/**
 * @file profile.cc
 * @brief Retains shared circular boundaries of reconstructed planar extrusions.
 * @details C++20 adaptation of SolidCore mesh reconstruction. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "profile.h"
#include "solid/construct/patch.h"
#include "solid/topo/periodic-turn.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail::Fit {

namespace {
using Ring  = std::vector<glm::dvec2>;
using Point = glm::dvec3;

/**
 * @brief Uses the original polygon to choose the sense of its fitted wire.
 * @param ring Closed source contour without a repeated endpoint.
 * @return True for a counterclockwise contour.
 */
bool Positive(const Ring& ring) {
    double     sum   = 0.;
    const auto first = ring.front();
    for (std::size_t i = 2; i < ring.size(); ++i) {
        const auto a = ring[i - 1] - first, b = ring[i] - first;
        sum += a.x * b.y - a.y * b.x;
    }
    return sum > 0.;
}

/**
 * @brief Produces the opposite parameterization of a straight segment or arc.
 * @param piece Unoriented fitted piece.
 * @return The same geometric support with the endpoints exchanged.
 */
SketchSegment Opposite(const SketchSegment& piece) {
    if (const auto* line = std::get_if<PlanarLine>(&piece)) {
        return PlanarLine{line->back(), line->front()};
    }
    auto arc = std::get<CircularArc>(piece);
    arc.start_ += arc.sweep_;
    arc.sweep_ = -arc.sweep_;
    return arc;
}

/**
 * @brief Builds a wire in material order, using separate rim identities for a lens.
 * @details A full circular hole uses two semicircles because a general patch loop
 * needs distinct corners. Their rational knot intervals do not split the wall.
 * @param ring Source polygon.
 * @param fitted Recovered segments or an empty buffer for a polygon.
 * @param outer True for the first loop.
 * @param pieces Shared station buffer in material order.
 */
void Append(
    const Ring&                    ring,
    std::span<const SketchSegment> fitted,
    bool                           outer,
    std::vector<SketchSegment>&    pieces) {
    if (fitted.size() == 1) {
        auto arc   = std::get<CircularArc>(fitted.front());
        arc.sweep_ = outer ? std::numbers::pi : -std::numbers::pi;
        pieces.emplace_back(arc);
        arc.start_ += arc.sweep_;
        pieces.emplace_back(arc);
        return;
    }
    const bool reverse = outer != Positive(ring);
    if (fitted.empty()) {
        for (std::size_t i = 0, n = ring.size(); i < n; ++i) {
            const auto a = reverse ? (n - i) % n : i;
            const auto b = reverse ? n - 1 - i : (i + 1) % n;
            pieces.emplace_back(PlanarLine{ring[a], ring[b]});
        }
    } else if (reverse) {
        for (auto i = fitted.rbegin(); i != fitted.rend(); ++i) {
            pieces.push_back(Opposite(*i));
        }
    } else {
        pieces.insert(pieces.end(), fitted.begin(), fitted.end());
    }
}
}

/**
 * @brief Creates matching planar caps and ruled walls with explicit shared edge identities.
 * @param rings Closed source contours.
 * @param fitted Fitted lines and arcs per contour.
 * @param frame Orthonormal lower cap.
 * @param height Positive distance between the caps.
 * @param periodic Join both halves of a complete circular wall.
 * @param perimeter Receives the total analytic wire length.
 * @return Closed candidate only after topology and contact validation.
 */
Body SweepLoops(
    std::span<const Ring>                       rings,
    std::span<const std::vector<SketchSegment>> fitted,
    const PlaneForm&                            frame,
    double                                      height,
    bool                                        periodic,
    double&                                     perimeter) {
    /*
     * Count each physical segment before allocating the shared buffers.
     * A single segment denotes a complete circle, never a partial arc.
     */
    constexpr std::size_t kMaxWalls = 4096;
    if (rings.empty() || rings.size() != fitted.size() || rings.size() > kMaxWalls / 2 ||
        !(height > 0. && std::isfinite(height))) {
        return {};
    }
    std::vector<unsigned> offsets(rings.size() + 1);
    std::size_t           arcs = 0;
    for (std::size_t i = 0; i < rings.size(); ++i) {
        const auto& loop  = fitted[i];
        const auto  count = loop.empty() ? rings[i].size() : std::max<std::size_t>(2, loop.size());
        if (rings[i].size() < 3 || count > kMaxWalls - offsets[i]) {
            return {};
        }
        for (const auto& piece : loop) {
            if (const auto* arc = std::get_if<CircularArc>(&piece)) {
                if (loop.size() == 1 && std::abs(arc->sweep_) != 2. * std::numbers::pi) {
                    return {};
                }
                arcs += loop.size() == 1 ? 2 : 1;
            } else if (loop.size() == 1 || !std::holds_alternative<PlanarLine>(piece)) {
                return {};
            }
        }
        offsets[i + 1] = offsets[i] + static_cast<unsigned>(count);
    }

    const auto                 n = offsets.back();
    std::vector<SketchSegment> pieces;
    pieces.reserve(n);
    for (std::size_t i = 0; i < rings.size(); ++i) {
        Append(rings[i], fitted[i], i == 0, pieces);
    }
    const auto               by = height * glm::cross(frame.du_, frame.dv_);
    std::vector<Point>       points(n * 2);
    std::vector<TrimmedFace> faces(n + 2);
    std::vector<CurveEdge>   edges;
    edges.reserve(2 * arcs);
    PlaneForm top = frame;
    top.origin_ += by;
    faces[0].surface_  = Surface::Plane(frame);
    faces[0].reversed_ = true;
    faces[1].surface_  = Surface::Plane(top);
    const auto place   = [&](glm::dvec2 p) {
        return frame.origin_ + p.x * frame.du_ + p.y * frame.dv_;
    };
    perimeter = 0.;
    for (std::size_t loop = 1; loop < offsets.size(); ++loop) {
        auto&      lower = loop == 1 ? faces[0].outer_ : faces[0].holes_.emplace_back();
        auto&      upper = loop == 1 ? faces[1].outer_ : faces[1].holes_.emplace_back();
        const auto begin = offsets[loop - 1], end = offsets[loop];
        lower.reserve(end - begin);
        upper.reserve(end - begin);
        for (unsigned i = begin; i < end; ++i) {
            const auto j    = i + 1 == end ? begin : i + 1;
            const auto back = end - 1 - (i - begin);
            lower.push_back(back);
            upper.push_back(i + n);
            faces[0].edge_ids_.push_back((back == begin ? end - 1 : back - 1) + 1);
            faces[1].edge_ids_.push_back(i + 1 + n);
            auto& wall     = faces[2 + i];
            wall.outer_    = {i, j, j + n, i + n};
            wall.edge_ids_ = {i + 1, 0, i + n + 1, 0};
            if (const auto* line = std::get_if<PlanarLine>(&pieces[i])) {
                points[i]     = place(line->front());
                wall.surface_ = Surface::Plane({points[i], place(line->back()) - points[i], by});
                perimeter += glm::distance(line->front(), line->back());
            } else {
                const auto& arc     = std::get<CircularArc>(pieces[i]);
                auto        segment = SegCurve(pieces[i], frame);
                if (!segment) {
                    return {};
                }
                auto curve = SegmentSpline(std::move(*segment));
                if (!curve) {
                    return {};
                }
                const auto p  = curve->Controls().front();
                points[i]     = Point(p) / p.w;
                wall.surface_ = Extrude(*curve, by);
                if (!wall.surface_) {
                    return {};
                }
                auto other = wall.surface_.IsoCurveChecked(1, 1.);
                if (!other) {
                    return {};
                }
                edges.push_back({
                    {i, j},
                    std::move(*curve), i + 1
                });
                edges.push_back({
                    {i + n, j + n},
                    std::move(*other), i + n + 1
                });
                perimeter += arc.radius_ * std::abs(arc.sweep_);
            }
            points[i + n] = points[i] + by;
        }
    }
    auto charts = Body::FromPatches(points, faces, edges);
    if (!charts || !periodic) {
        return charts;
    }
    std::vector<unsigned> pairs;
    for (std::size_t i = 0; i < fitted.size(); ++i) {
        if (fitted[i].size() == 1) {
            pairs.push_back(offsets[i] + 2);
        }
    }
    if (pairs.empty()) {
        return charts;
    }
    return PeriodicTurn::JoinProfile(std::move(charts), pairs);
}

}
