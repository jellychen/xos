/**
 * @file sketch-fields.cc
 * @brief Builds finite tool strips with tangent continuations for open sketches.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "side-field.h"

#include "solid/sketch/area.h"
#include "solid/sketch/frame.h"
#include "solid/sketch/profile.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

/**
 * @brief Shared data for all the sketch chains on one plane.
 */
struct SweepFrame {
    /**
     * @brief Placement, unit sweep direction and common tool reach.
     */
    const PlaneForm& plane_;
    glm::dvec3       direction_;
    double           far_;
    glm::dvec2       heights_;

    /**
     * @brief Appends a plane bounded along its line segment.
     * @param field Destination chain.
     * @param a First endpoint in sketch coordinates.
     * @param b Second endpoint in sketch coordinates.
     * @return False for a singular plane.
     */
    bool Line(SideField& field, glm::dvec2 a, glm::dvec2 b) const {
        const auto   start  = PlanePoint(plane_, a);
        const auto   delta  = PlanePoint(plane_, b) - start;
        const double length = glm::length(delta);
        if (!(length > 0. && std::isfinite(length))) {
            return false;
        }
        auto surface = Surface::Plane({start, direction_, delta / length});
        if (!surface) {
            return false;
        }
        field.patches_.emplace_back(std::move(surface), false, glm::dvec2(0., length));
        return true;
    }

    /**
     * @brief Appends an axial arc or exact rational tensor strips.
     * @param field Destination chain.
     * @param segment Curved segment in sketch coordinates.
     * @return False for an invalid segment or surface.
     */
    bool Curved(SideField& field, const SketchSegment& segment) const {
        const auto normal = PlaneNormal(plane_);
        if (const auto* arc = std::get_if<CircularArc>(&segment)) {
            if (!(std::abs(arc->sweep_) <= 2. * std::numbers::pi && arc->sweep_ != 0. &&
                  std::isfinite(arc->start_))) {
                return false;
            }
            if (glm::length(glm::cross(direction_, normal)) <= 1.e-12) {
                auto surface = Surface::Axial(
                    {AxialKind::LINEAR,
                     arc->radius_,
                     arc->radius_,
                     1.,
                     PlanePoint(plane_, arc->center_),
                     plane_.du_,
                     normal});
                if (!surface) {
                    return false;
                }
                const auto a = arc->start_, b = a + arc->sweep_;
                field.patches_.emplace_back(
                    std::move(surface),
                    arc->sweep_ > 0.,
                    glm::dvec2(std::min(a, b), std::max(a, b)));
                return true;
            }
        }

        /*
         * Store two homogeneous controls per source pole with U running
         * along the sweep. This preserves weights and the left-side normal.
         */
        auto placed = SegCurve(segment, plane_);
        auto spline = placed ? SegmentSpline(std::move(*placed)) : std::nullopt;
        if (!spline) {
            return false;
        }
        const auto              pieces = spline->BezierPieces();
        const auto              linear = Basis::Uniform(1);
        std::vector<glm::dvec4> net;
        for (const auto& piece : pieces) {
            net.clear();
            net.reserve(2 * piece.Controls().size());
            for (const auto& pole : piece.Controls()) {
                if (!(pole.w > 0.)) {
                    return false;
                }
                const auto point = glm::dvec3(pole) / pole.w;
                for (auto h : {heights_.x, heights_.y}) {
                    net.emplace_back((point + direction_ * h) * pole.w, pole.w);
                }
            }
            auto surface = Surface::Nurbs(*linear, piece.Space(), net);
            if (!surface) {
                return false;
            }
            field.patches_.emplace_back(std::move(surface));
        }
        return !pieces.empty();
    }
};

/**
 * @brief Extends a chain in the outward tangent direction of either endpoint.
 * @param segment First or last segment.
 * @param start Select the start tangent reversed or the forward end tangent.
 * @param far Extension length.
 * @return Far endpoint in sketch coordinates, absent for a stationary end.
 */
std::optional<glm::dvec2> Extend(const SketchSegment& segment, bool start, double far) {
    const auto point = SegmentPoint(segment, start ? 0. : 1.);
    if (!point) {
        return {};
    }
    glm::dvec2 tangent;
    if (const auto* line = std::get_if<PlanarLine>(&segment)) {
        tangent = line->back() - line->front();
    } else {
        auto       placed = SegCurve(segment);
        const auto spline = placed ? SegmentSpline(std::move(*placed)) : std::nullopt;
        if (!spline) {
            return {};
        }
        const auto range = spline->Space().Range();
        const auto jet   = spline->Jet(start ? range.x : range.y, 1, !start);
        if (!jet) {
            return {};
        }
        tangent = glm::dvec2((*jet)[1]);
    }
    const auto length = glm::length(tangent);
    if (!(length > 0. && std::isfinite(length))) {
        return {};
    }
    return *point + (tangent / length) * (start ? -far : far);
}

/**
 * @brief Preserves patch order and extends only the two open ends.
 * @param frame Shared sketch extrusion.
 * @param chain Borrowed, ordered segments.
 * @param field Output for this chain.
 * @return True when the whole chain is valid.
 */
bool BuildChain(const SweepFrame& frame, std::span<const SketchSegment> chain, SideField& field) {
    if (chain.empty()) {
        return false;
    }
    auto a = SegmentPoint(chain.front(), 0.), b = SegmentPoint(chain.back(), 1.);
    if (!a || !b) {
        return false;
    }
    field.patches_.reserve(chain.size() + 2);
    const bool closed = glm::distance(*a, *b) <= 1.e-9 * (1. + glm::length(*a));
    field.kind_       = closed ? FieldKind::LOOP : FieldKind::CURVE;
    auto first = a, last = b;

    /*
     * Closed chains use their area sign. Open chains extend the first and
     * last lines in place, adding strips only at curved ends.
     */
    if (closed) {
        const auto area = LoopSignedArea(chain);
        if (!area) {
            return false;
        }
        field.ahead_ = area->value_ > 0.;
    } else {
        first = Extend(chain.front(), true, frame.far_);
        last  = Extend(chain.back(), false, frame.far_);
        if (!first || !last ||
            (!std::holds_alternative<PlanarLine>(chain.front()) &&
             !frame.Line(field, *first, *a))) {
            return false;
        }
    }
    for (const auto& segment : chain) {
        if (const auto* line = std::get_if<PlanarLine>(&segment)) {
            if (!frame.Line(
                    field,
                    &segment == &chain.front() ? *first : line->front(),
                    &segment == &chain.back() ? *last : line->back())) {
                return false;
            }
        } else if (!frame.Curved(field, segment)) {
            return false;
        }
    }
    return closed || std::holds_alternative<PlanarLine>(chain.back()) ||
           frame.Line(field, *b, *last);
}

}

/**
 * @brief Expands the body box by its diagonal plus one and projects all eight corners.
 * @param tool Common sketch plane and optional sweep.
 * @param bounds Model bounds.
 * @return One field per chain or no result on failure.
 */
std::optional<std::vector<SideField>> SketchFields(
    const SketchCuts&                        tool,
    const std::pair<glm::dvec3, glm::dvec3>& bounds) {
    std::size_t remaining = 4096;
    for (const auto& chain : tool.curves_) {
        if (chain.empty() || chain.size() > remaining) {
            return {};
        }
        remaining -= chain.size();
    }
    const auto& plane = tool.plane_;
    if (!(std::abs(glm::dot(plane.du_, plane.du_) - 1.) <= 1.e-10 &&
          std::abs(glm::dot(plane.dv_, plane.dv_) - 1.) <= 1.e-10 &&
          std::abs(glm::dot(plane.du_, plane.dv_)) <= 1.e-10)) {
        return {};
    }
    const auto   n         = glm::normalize(PlaneNormal(plane));
    auto         direction = tool.along_ ? glm::normalize(*tool.along_) : n;
    const double dot       = glm::dot(n, direction);
    if (!(std::abs(dot) >= 1.e-6)) {
        return {};
    }
    if (dot < 0.) {
        direction = -direction;
    }
    const auto pad = glm::distance(bounds.first, bounds.second) + 1.;
    const auto low = bounds.first - pad, high = bounds.second + pad;
    const auto far = glm::distance(low, high) + glm::distance(plane.origin_, (low + high) * .5);
    if (!std::isfinite(far)) {
        return {};
    }
    double lo = std::numeric_limits<double>::infinity(), hi = -lo;
    for (unsigned k = 0; k < 8; ++k) {
        const glm::dvec3 corner(
            k & 1 ? high.x : low.x, k & 2 ? high.y : low.y, k & 4 ? high.z : low.z);
        const auto height = glm::dot(corner - plane.origin_, n) / std::abs(dot);
        lo                = std::min(lo, height);
        hi                = std::max(hi, height);
    }
    const SweepFrame frame{
        plane, direction, far, {lo, hi}
    };
    std::vector<SideField> fields(tool.curves_.size());
    for (std::size_t i = 0; i < fields.size(); ++i) {
        if (!BuildChain(frame, tool.curves_[i], fields[i])) {
            return {};
        }
    }
    return fields;
}

}
