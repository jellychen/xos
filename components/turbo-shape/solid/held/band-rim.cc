/**
 * @file band-rim.cc
 * @brief Preserves trim identities and signed circle sweeps on a planar lip.
 * @details Adapted from SolidCraft feature-plastic. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "band-rim.h"

#include "solid/sketch/profile.h"

#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

namespace {
using UV = glm::dvec2;

/**
 * @brief Evaluates a unit tangent in traversal order at a lip corner.
 * @param segment Directed line or circle interval.
 * @param end True for the incoming tangent.
 * @return Unit direction, absent on unsupported or collapsed edges.
 */
std::optional<UV> Direction(const SketchSegment& segment, bool end) {
    if (const auto* line = std::get_if<PlanarLine>(&segment)) {
        const auto delta  = (*line)[1] - (*line)[0];
        const auto length = glm::length(delta);
        if (length > 0. && std::isfinite(length)) {
            return delta / length;
        }
    } else if (const auto* arc = std::get_if<CircularArc>(&segment)) {
        const auto angle = arc->start_ + (end ? arc->sweep_ : 0.);
        return UV(-std::sin(angle), std::cos(angle)) * std::copysign(1., arc->sweep_);
    }
    return {};
}

/**
 * @brief Moves the support at a shared corner without clipping its interval prematurely.
 * @param segment Source segment.
 * @param corner Shared point.
 * @param normal Inward unit normal in sketch coordinates.
 * @param width Positive lip width.
 * @return Infinite support in line or circular form.
 */
SketchSegment Moved(const SketchSegment& segment, UV corner, UV normal, double width) {
    if (const auto* arc = std::get_if<CircularArc>(&segment)) {
        auto offset = *arc;
        offset.radius_ -= std::copysign(width, arc->sweep_);
        return offset;
    }
    const auto p = corner + normal * width;
    return PlanarLine{p, p + UV(normal.y, -normal.x)};
}

/**
 * @brief Resolves one tangent, mitred or re-cut line and arc junction.
 * @param before Incoming segment.
 * @param after Outgoing segment.
 * @param width Offset into the material.
 * @param smooth Angular limit for a common normal.
 * @return Joint and whether the adjacent arcs must be re-trimmed.
 */
std::optional<std::pair<UV, bool>>
Joint(const SketchSegment& before, const SketchSegment& after, double width, double smooth) {
    const auto a = Direction(before, true), b = Direction(after, false),
               p = SegmentPoint(before, 1.);
    if (!a || !b || !p) {
        return {};
    }
    const UV   left(-a->y, a->x), right(-b->y, b->x);
    const auto angle = std::atan2(std::abs(a->x * b->y - a->y * b->x), glm::dot(*a, *b));
    if (angle <= smooth) {
        return std::pair{*p + left * width, false};
    }
    if (std::holds_alternative<PlanarLine>(before) && std::holds_alternative<PlanarLine>(after)) {
        const auto meet = 1. + glm::dot(left, right);
        if (!(meet > 1.e-9)) {
            return {};
        }
        return std::pair{*p + (left + right) * (width / meet), false};
    }
    const auto hits =
        SegmentCrossings(Moved(before, *p, left, width), Moved(after, *p, right, width));
    if (!hits.count_) {
        return {};
    }
    const auto& q      = hits.points_;
    const bool  second = hits.count_ == 2 && glm::distance(q[1], *p) < glm::distance(q[0], *p);
    return std::pair{q[second], true};
}
}

/**
 * @brief Offsets the complete contour while refusing a lost edge or a changed turn.
 * @param input Ordered line and arc loop.
 * @param width Positive distance to the left.
 * @param tolerance Maximum gap treated as contact.
 * @return Ordered simple offset, preserving one segment per wall.
 */
std::optional<std::vector<SketchSegment>>
BandRim::Inset(std::span<const SketchSegment> input, double width, double tolerance) {
    if (input.size() < 2 ||
        !(width > 0. && std::isfinite(width) && tolerance > 0. && std::isfinite(tolerance))) {
        return {};
    }
    std::vector<std::pair<UV, bool>> corners;
    corners.reserve(input.size());
    for (std::size_t i = 0; i < input.size(); ++i) {
        const auto joint =
            Joint(input[i ? i - 1 : input.size() - 1], input[i], width, tolerance / width);
        if (!joint) {
            return {};
        }
        corners.push_back(*joint);
    }
    std::vector<SketchSegment> result;
    result.reserve(input.size());
    for (std::size_t i = 0; i < input.size(); ++i) {
        const auto& [a, recutA] = corners[i];
        const auto& [b, recutB] = corners[(i + 1) % input.size()];
        if (const auto* source = std::get_if<CircularArc>(&input[i])) {
            auto arc = *source;
            arc.radius_ -= std::copysign(width, arc.sweep_);
            if (!(arc.radius_ > tolerance)) {
                return {};
            }
            const auto angle = [&](UV p) {
                const auto r = p - arc.center_;
                return std::atan2(r.y, r.x);
            };
            const auto moved = [](double x) {
                constexpr double turn = 2. * std::numbers::pi;
                return x - turn * std::round(x / turn);
            };
            const auto start = recutA ? angle(a) : arc.start_;
            const auto end   = arc.start_ + arc.sweep_;
            arc.sweep_ += recutB ? moved(angle(b) - end) : 0.;
            arc.sweep_ -= moved(start - arc.start_);
            arc.start_ = start;
            if (!(std::abs(arc.sweep_) > 1.e-9 && arc.sweep_ * source->sweep_ > 0.)) {
                return {};
            }
            result.emplace_back(arc);
        } else {
            const auto d = Direction(input[i], false);
            if (!d || !(glm::dot(b - a, *d) > 1.e-9)) {
                return {};
            }
            result.emplace_back(PlanarLine{a, b});
        }
    }
    if (LoopCrossesItself(result, tolerance).value_or(true)) {
        return {};
    }
    return result;
}

/**
 * @brief Reads the loop in the material-on-left convention.
 * @param shell Input snapshot.
 * @param loop Contiguous range of oriented uses.
 * @return Local edge keys and corresponding starting vertices.
 */
BandRim BandRim::Read(const Boundary& shell, const Loop& loop) {
    BandRim rim;
    rim.vertices_.reserve(loop.size_);
    rim.edges_.reserve(loop.size_);
    for (unsigned i = 0; i < loop.size_; ++i) {
        const auto& use = shell.uses_[loop.first_ + i];
        rim.vertices_.push_back(use.vertex_);
        rim.edges_.push_back(use.edge_ + 1);
    }
    return rim;
}

/**
 * @brief Preserves the angular interval of each arc in the selected face frame.
 * @param shell Immutable spatial geometry.
 * @param query Native circle recognition for the source.
 * @param frame Outward orthonormal frame.
 * @return Directed sketch or no value for a noncircular nonlinear edge.
 */
std::optional<std::vector<SketchSegment>>
BandRim::Profile(const Boundary& shell, const BodyQuery& query, const PlaneForm& frame) const {
    const auto project = [&](glm::dvec3 point) {
        const auto d = point - frame.origin_;
        return glm::dvec2(glm::dot(d, frame.du_), glm::dot(d, frame.dv_));
    };
    const auto                 normal = glm::cross(frame.du_, frame.dv_);
    std::vector<SketchSegment> result;
    result.reserve(edges_.size());
    for (std::size_t i = 0; i < edges_.size(); ++i) {
        const auto  edge  = edges_[i] - 1;
        const auto  a     = project(shell.vertices_[vertices_[i]]);
        const auto  b     = project(shell.vertices_[vertices_[(i + 1) % edges_.size()]]);
        const auto* curve = shell.geometry_ ? &shell.geometry_->curves_[edge] : nullptr;
        if (!curve || !*curve ||
            ((*curve)->Space().Degree() == 1 && (*curve)->Controls().size() == 2)) {
            result.emplace_back(PlanarLine{a, b});
            continue;
        }
        const auto arc = query.EdgeCircle(edge);
        if (!arc || !(std::abs(glm::dot(arc->axis_, normal)) > 1. - 1.e-10)) {
            return {};
        }
        const auto center   = project(arc->center_);
        const auto r        = a - center;
        const bool forward  = shell.uses_[shell.edges_[edge].x].vertex_ == vertices_[i];
        const bool positive = forward == (glm::dot(arc->axis_, normal) > 0.);
        result.emplace_back(CircularArc{
            center, arc->radius_, std::atan2(r.y, r.x), positive ? arc->angle_ : -arc->angle_});
    }
    return result;
}

/**
 * @brief Installs the exterior first and appends subsequent holes in face order.
 * @param face Receiving cap.
 * @param reverse Whether the adjacent wall uses the forward trim.
 */
void BandRim::Append(TrimmedFace& face, bool reverse) const {
    auto& ring = face.outer_.empty() ? face.outer_ : face.holes_.emplace_back();
    if (!reverse) {
        ring = vertices_;
        face.edge_ids_.insert(face.edge_ids_.end(), edges_.begin(), edges_.end());
        return;
    }
    ring.reserve(vertices_.size());
    ring.push_back(vertices_.front());
    ring.insert(ring.end(), vertices_.rbegin(), vertices_.rend() - 1);
    face.edge_ids_.insert(face.edge_ids_.end(), edges_.rbegin(), edges_.rend());
}

}
