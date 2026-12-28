/**
 * @file held-kernel.cc
 * @brief Verifies construction candidates and preserves incidence across exchange.
 * @details C++20 adaptation of SolidCore held geometry. See solid/NOTICE.
 */

#include "held-kernel.h"

#include "solid/boolean/material.h"
#include "solid/construct/extrude.h"
#include "solid/construct/loft.h"
#include "solid/construct/revolve.h"
#include "solid/runtime/work-scope.h"
#include "solid/topo/edge-pick.h"
#include "solid/topo/periodic-turn.h"
#include "solid/topo/round-profile.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <unordered_map>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {

/**
 * @brief Keeps a batch private until all candidate shells pass inspection.
 * @param regions Input sketch sequence.
 * @param make Constructs one region without mutating it.
 * @return All accepted bodies in order or no value on failure.
 */
template <class Factory>
std::optional<std::vector<HeldBody>> Collect(std::span<const Region> regions, Factory make) {
    if (regions.empty()) {
        return {};
    }
    std::vector<HeldBody> output;
    output.reserve(regions.size());
    for (const auto& region : regions) {
        const auto& f = region.frame_;
        if (!(std::isfinite(f.origin_.x) && std::isfinite(f.origin_.y) &&
              std::isfinite(f.origin_.z) && std::abs(glm::dot(f.du_, f.du_) - 1.) <= 1.e-8 &&
              std::abs(glm::dot(f.dv_, f.dv_) - 1.) <= 1.e-8 &&
              std::abs(glm::dot(f.du_, f.dv_)) <= 1.e-8)) {
            return {};
        }
        auto item = HeldKernel::Hold(make(region));
        if (!item) {
            return {};
        }
        output.push_back(std::move(*item));
    }
    return output;
}

/**
 * @brief Snaps polygon vertices near the axis and merges straight runs on it.
 * @param loop Cyclic sketch vertices.
 * @param origin Local axis origin.
 * @param direction Unit axis direction.
 * @return False if the snapped loop has fewer than three vertices.
 */
bool SnapAxis(std::vector<glm::dvec2>& loop, glm::dvec2 origin, glm::dvec2 direction) {
    if (loop.size() < 3) {
        return false;
    }
    std::size_t snapped = 0;
    for (auto& p : loop) {
        const auto projected = origin + direction * glm::dot(p - origin, direction);
        if (glm::length(p - projected) < 1.e-4) {
            p = projected;
            ++snapped;
        }
    }
    if (snapped < 3) {
        return true;
    }
    const auto on = [&](glm::dvec2 p) {
        p -= origin;
        return std::abs(direction.x * p.y - direction.y * p.x) < 1.e-9;
    };
    const auto  first    = loop.front();
    auto        previous = loop.back();
    std::size_t count    = 0;
    for (std::size_t i = 0; i < loop.size(); ++i) {
        const auto p = loop[i], next = i + 1 == loop.size() ? first : loop[i + 1];
        if (!(on(previous) && on(p) && on(next) && glm::dot(p - previous, next - p) > 0.)) {
            loop[count++] = p;
        }
        previous = p;
    }
    loop.resize(count);
    return count >= 3;
}

}

/**
 * @brief Accepts a closed candidate only after the complete native inspection.
 * @param body Candidate solid.
 * @return Inspected native body or no value on failure.
 */
std::optional<HeldBody> HeldKernel::Hold(Body body) {
    if (!body || !body.Check()) {
        return {};
    }
    return HeldBody(std::move(body));
}

/**
 * @brief Reconstructs geometry and local identity maps in one inspection pass.
 * @param record Independent input boundary and vertex tolerances.
 * @return Independent body and source-to-local maps or no value on invalid input.
 */
std::optional<ImportedBody> HeldKernel::Import(const BodyRecord& record) {
    const auto& shell      = record.shell_;
    const auto& tolerances = record.vertex_tolerances_;
    if (!(record.placement_zone_ >= 0. && record.placement_zone_ <= 1.) ||
        (record.placement_zone_ != 0. &&
         !std::ranges::all_of(tolerances, [&](double t) { return t == record.placement_zone_; })) ||
        tolerances.size() != shell.vertices_.size() ||
        std::ranges::any_of(tolerances, [](double t) { return !(t <= 1. && .5 * t > 0.); })) {
        return {};
    }
    Body rebuilt;
    if (!shell.Inspect(CheckLevel::ALL, 0., {}, &rebuilt) || !rebuilt) {
        return {};
    }
    rebuilt.placement_zone_ = record.placement_zone_;
    const auto& dest        = rebuilt.Shell();
    if (dest.vertices_ != shell.vertices_ || dest.faces_.size() != shell.faces_.size() ||
        dest.edges_.size() != shell.edges_.size() || dest.uses_.size() != shell.uses_.size() ||
        dest.loops_.size() != shell.loops_.size()) {
        return {};
    }

    ImportedBody result{HeldBody(std::move(rebuilt)), {}, {}};
    if (shell.seams_) {
        for (std::size_t i = 0; i < tolerances.size(); ++i) {
            if (result.body_.VertexTolerance(i) != tolerances[i]) {
                return {};
            }
        }
    } else if (record.placement_zone_ == 0. && !std::ranges::all_of(tolerances, [](double v) {
                   return v == 2. * ZoneTolerance();
               })) {
        result.body_.tolerances_ = std::make_shared<const std::vector<double>>(tolerances);
    }
    result.faces_.resize(dest.faces_.size());
    std::iota(result.faces_.begin(), result.faces_.end(), std::uint64_t{0});
    result.edges_.reserve(dest.edges_.size());
    for (std::size_t i = 0; i < dest.uses_.size(); ++i) {
        const auto& a = shell.uses_[i];
        const auto& b = dest.uses_[i];
        if (a.vertex_ != b.vertex_ || a.twin_ != b.twin_ || a.loop_ != b.loop_ ||
            a.next_ != b.next_ || shell.loops_[a.loop_].face_ != dest.loops_[b.loop_].face_) {
            return {};
        }
    }
    for (const auto pair : shell.edges_) {
        result.edges_.push_back(dest.uses_[pair.x].edge_);
    }
    return result;
}

/**
 * @brief Extrudes each sketch between two signed plane levels in input order.
 * @param regions Ordered polygonal profiles with their frames.
 * @param start First normal level.
 * @param end Second normal level.
 * @return All solids in order or no value if any profile fails.
 */
std::optional<std::vector<HeldBody>>
HeldKernel::Extrude(std::span<const Region> regions, double start, double end) {
    if (!std::isfinite(start) || !std::isfinite(end)) {
        return {};
    }
    const auto [low, high] = std::minmax(start, end);
    const auto height      = high - low;
    if (!(height >= 1.e-6 && std::isfinite(height))) {
        return {};
    }
    return Collect(regions, [&](const Region& region) {
        auto  profile = region;
        auto& plane   = profile.frame_;
        plane.origin_ += low * glm::cross(plane.du_, plane.dv_);
        return Solid::Extrude(profile, height);
    });
}

/**
 * @brief Revolves regions about an axis expressed in the sketch frame.
 * @param regions Ordered polygonal regions.
 * @param origin Point on the local axis.
 * @param direction Nonzero local axis direction.
 * @param angle Signed radians.
 * @return Closed solids in order or no value on failure.
 */
std::optional<std::vector<HeldBody>> HeldKernel::Revolve(
    std::span<const Region> regions,
    glm::dvec2              origin,
    glm::dvec2              direction,
    double                  angle) {
    const auto length = glm::length(direction);
    if (!(length > 0. && std::isfinite(length) && std::isfinite(origin.x) &&
          std::isfinite(origin.y) && std::isfinite(angle) && std::abs(angle) >= 1.e-6)) {
        return {};
    }
    direction /= length;
    return Collect(regions, [&](const Region& region) {
        const auto& frame   = region.frame_;
        const auto  at      = frame.origin_ + origin.x * frame.du_ + origin.y * frame.dv_;
        const auto  axis    = direction.x * frame.du_ + direction.y * frame.dv_;
        auto        profile = region;
        if (!SnapAxis(profile.outer_, origin, direction)) {
            return Body{};
        }
        for (auto& loop : profile.holes_) {
            if (!SnapAxis(loop, origin, direction)) {
                return Body{};
            }
        }

        bool       negative = false, positive = false;
        glm::dvec2 far{};
        double     reach = 0.;
        for (auto p : profile.outer_) {
            const auto v      = p - origin;
            const auto offset = direction.x * v.y - direction.y * v.x;
            positive |= offset > 1.e-7;
            negative |= offset < -1.e-7;
            if (std::abs(offset) > reach) {
                reach = std::abs(offset);
                far   = p;
            }
        }
        if (negative == positive) {
            return Body{};
        }
        const auto delta  = (frame.origin_ + far.x * frame.du_ + far.y * frame.dv_) - at;
        const auto radial = delta - axis * glm::dot(delta, axis);
        const bool flip = glm::dot(glm::cross(axis, radial), glm::cross(frame.du_, frame.dv_)) < 0.;
        return Solid::Revolve(profile, {at, flip != (angle < 0.) ? -axis : axis}, std::abs(angle));
    });
}

/**
 * @brief Merges coplanar profiles and extrudes their material together.
 * @param regions Coplanar profiles.
 * @param start Lower level.
 * @param end Upper level.
 * @return One inspected compound or no value for invalid material.
 */
std::optional<BodyCompound>
HeldKernel::ExtrudeMaterial(std::span<const Region> regions, double start, double end) {
    auto parts = Solid::ExtrudeMaterial(regions, start, end);
    if (!parts || parts->empty() || parts->size() > UINT32_MAX) {
        return {};
    }
    for (const auto& part : *parts) {
        if (!part.Check()) {
            return {};
        }
    }
    BodyCompound result;
    result.pieces_ = std::move(*parts);
    result.sources_.resize(result.pieces_.size());
    std::iota(result.sources_.begin(), result.sources_.end(), std::uint32_t{0});
    return result;
}

/**
 * @brief Extrudes a profile with an optional straight foot and mitered draft.
 * @param region Sketch profile.
 * @param height Signed normal travel.
 * @param draft Inward draft angle in radians.
 * @param foot Straight length before the draft.
 * @return Inspected native body or no value on failure.
 */
std::optional<HeldBody>
HeldKernel::ExtrudeTapered(const Region& region, double height, double draft, double foot) {
    return Hold(Solid::TaperedExtrude(region, height, draft, foot));
}

/**
 * @brief Builds a full sphere with a validated natural seam.
 * @param center Sphere center.
 * @param radius Positive radius.
 * @param place Optional placement.
 * @return Inspected native body or no value on failure.
 */
std::optional<HeldBody>
HeldKernel::Ball(const glm::dvec3& center, double radius, const glm::dmat4& place) {
    return Hold(Solid::Ball(center, radius, place));
}

/**
 * @brief Caps a directed sweep of a closed spatial profile.
 * @param profile Oriented curve chains.
 * @param direction Travel direction.
 * @param distance Sweep length.
 * @return Inspected native body or no value on failure.
 */
std::optional<HeldBody> HeldKernel::ExtrudeCurves(
    std::span<const Curve> profile,
    const glm::dvec3&      direction,
    double                 distance) {
    return Hold(Solid::Extrude(profile, direction, distance));
}

/**
 * @brief Turns a closed spatial profile with caps on a partial turn.
 * @param profile Oriented spatial profile.
 * @param axis World axis.
 * @param angle Signed radians.
 * @return Inspected native body or no value on failure.
 */
std::optional<HeldBody>
HeldKernel::RevolveCurves(std::span<const Curve> profile, const RotationAxis& axis, double angle) {
    const RotationAxis directed{axis.origin_, angle < 0. ? -axis.direction_ : axis.direction_};
    return Hold(Solid::Revolve(profile, directed, std::abs(angle)));
}

/**
 * @brief Carries a sketch along a chain of spatial curves.
 * @param region Section.
 * @param path Ordered spine.
 * @param frame Orientation law.
 * @return Inspected native body or no value on failure.
 */
std::optional<HeldBody>
HeldKernel::Sweep(const Region& region, std::span<const Curve> path, SweepFrame frame) {
    return Hold(Solid::Sweep(region, path, frame));
}

/**
 * @brief Sweeps a sketch along piecewise sampled paths with placement laws.
 * @param region Section.
 * @param path Path spans.
 * @param options Placement, twist, scaling and rail laws.
 * @return Inspected native body or no value on failure.
 */
std::optional<HeldBody> HeldKernel::SweepPoints(
    const Region&               region,
    std::span<const PointPiece> path,
    const SweepOptions&         options) {
    return Hold(Solid::SweepPoints(region, path, options));
}

/**
 * @brief Sweeps a meridian profile along a signed helix.
 * @param region Meridian section.
 * @param helix Pitch, axis, turns and radial law.
 * @return Inspected native body or no value on failure.
 */
std::optional<HeldBody> HeldKernel::SweepHelix(const Region& region, const Helix& helix) {
    return Hold(Solid::SweepHelix(region, helix));
}

/**
 * @brief Connects matching planar regions including their holes.
 * @param sections Ordered regions.
 * @param degree Requested loft degree.
 * @return Inspected native body or no value on failure.
 */
std::optional<HeldBody> HeldKernel::LoftRegions(std::span<const Region> sections, unsigned degree) {
    return Hold(Solid::Loft(sections, degree));
}

/**
 * @brief Interpolates closed spatial section curves without guide rails.
 * @param sections Matched profile sections.
 * @param degree Requested loft degree.
 * @return Inspected native body or no value on failure.
 */
std::optional<HeldBody> HeldKernel::Loft(
    std::span<const std::vector<Curve>> sections,
    unsigned                            degree) {
    return Hold(Solid::Loft(sections, degree));
}

/**
 * @brief Closes a planar profile at a finite apex.
 * @param section Base profile.
 * @param apex World apex.
 * @return Inspected native body or no value on failure.
 */
std::optional<HeldBody> HeldKernel::LoftToPoint(const Region& section, const glm::dvec3& apex) {
    return Hold(Solid::LoftToPoint(section, apex, false));
}

/**
 * @brief Closes a profile at a tangent apex with quarter-ellipse walls.
 * @param section Base profile.
 * @param apex World apex.
 * @return Inspected native body or no value on failure.
 */
std::optional<HeldBody> HeldKernel::LoftToPointTangent(
    const Region&     section,
    const glm::dvec3& apex) {
    return Hold(Solid::LoftToPoint(section, apex, true));
}

/**
 * @brief Tests mirror symmetry of the combined material.
 * @param parts Native held solids.
 * @param origin Point on the mirror plane.
 * @param normal Mirror plane normal.
 * @return Symmetry verdict or no value for unresolved input.
 */
std::optional<bool>
HeldKernel::MirrorSymmetric(std::span<const HeldBody> parts, glm::dvec3 origin, glm::dvec3 normal) {
    std::vector<Body> inputs;
    inputs.reserve(parts.size());
    for (const auto& part : parts) {
        inputs.push_back(part.Native());
    }
    return Solid::MirrorSymmetric(inputs, origin, normal);
}

namespace {

using Point = glm::dvec3;

/**
 * @brief Measures a curved pick against 512 segments of its native interval.
 * @param shell Boundary retaining the spatial curve.
 * @param index Local edge id.
 * @param pick World point.
 * @return Shortest distance or infinity for a failed evaluation.
 */
double CurveDistance(const Boundary& shell, std::size_t index, Point pick) {
    constexpr auto far   = std::numeric_limits<double>::infinity();
    const auto&    curve = *shell.geometry_->curves_[index];
    const auto     range = curve.Space().Range();
    auto           prev  = curve.Point(range.x);
    if (!prev) {
        return far;
    }
    double best = far;
    for (unsigned i = 1; i <= 512; ++i) {
        auto next = curve.Point(range.x + (range.y - range.x) * double(i) / 512.);
        if (!next) {
            return far;
        }
        const auto   v       = *next - *prev;
        const auto   length2 = glm::dot(v, v);
        const double t =
            length2 > 0. ? std::clamp(glm::dot(pick - *prev, v) / length2, 0., 1.) : 0.;
        best = std::min(best, glm::distance(pick, *prev + t * v));
        prev = next;
    }
    return best;
}

/**
 * @brief Resolves ordered edge picks on the same input without unpacking parallel arrays.
 * @param body Immutable source.
 * @param count Number of selected edges.
 * @param at Returns the point and size at the requested index.
 * @param kind Requested normal section.
 * @param second Additional dimension for an asymmetric bevel.
 * @param flip Reversed side priority.
 * @return Closed candidate or an invalid handle on unsupported input.
 */
template <class Selection>
Body EditSelections(
    const Body&      body,
    std::size_t      count,
    const Selection& at,
    BlendKind        kind,
    double           second,
    bool             flip) {
    if (!body || !count || count > body.Shell().edges_.size() || WorkScope::Cancelled()) {
        return {};
    }
    const auto& shell  = body.Shell();
    const auto  bounds = body.Bounds();
    if (!bounds) {
        return {};
    }
    const auto             size  = glm::length(bounds->second - bounds->first);
    const auto             reach = .05 * size + 1.e-3;
    const auto             round = Detail::ReadRoundProfile(body);
    std::vector<EdgeBlend> edits;
    edits.reserve(count);
    std::vector<unsigned char> used(shell.edges_.size());
    for (std::size_t i = 0; i < count; ++i) {
        const auto [p, dimension] = at(i);
        if (!(dimension > 1.e-6 && dimension < 1.e6 && std::isfinite(p.x) && std::isfinite(p.y) &&
              std::isfinite(p.z)) ||
            WorkScope::Cancelled()) {
            return {};
        }
        auto        best     = std::numeric_limits<double>::infinity();
        std::size_t selected = shell.edges_.size();
        for (std::size_t j = 0; j < shell.edges_.size(); ++j) {
            if (round || (shell.geometry_ && shell.geometry_->turn_)) {
                const auto faces = body.EdgeFaces(j);
                if (!faces || faces->x == faces->y ||
                    (round && std::min(faces->x, faces->y) >= 2)) {
                    continue;
                }
            }
            double distance;
            if (shell.geometry_ && shell.geometry_->curves_[j]) {
                distance = CurveDistance(shell, j, p);
            } else {
                const auto hit = ClosestEdgePoint(body, j, p);
                if (!hit) {
                    return {};
                }
                distance = hit->distance_;
            }
            if (distance < best) {
                best     = distance;
                selected = j;
            }
        }
        if (selected >= used.size() || best > reach || used[selected]) {
            return {};
        }
        used[selected] = 1;
        edits.push_back({selected, kind, dimension, second, flip});
    }
    // A picked half-circle selects the complete end of the native cylinder.
    // Keep the section-based operation for other placements and section laws.
    if (round && !round->inner_ && kind == BlendKind::CHAMFER) {
        const auto& wall = *round->outer_;
        if (wall.radius_ == wall.end_radius_ && wall.origin_ == Point(0.) &&
            wall.x_ == Point(1., 0., 0.) && wall.z_ == Point(0., 0., 1.)) {
            glm::dvec2 cuts{};
            for (const auto& edit : edits) {
                const auto pair = body.EdgeFaces(edit.edge_);
                if (!pair || std::min(pair->x, pair->y) > 1) {
                    return {};
                }
                cuts[std::min(pair->x, pair->y)] = edit.size_;
            }
            return Detail::PeriodicTurn::Chamfer(wall.radius_, wall.height_, cuts.x, cuts.y);
        }
    }
    return BlendEdges(body, edits);
}

/**
 * @brief Adapts a common dimension or parallel pick and size arrays to an edge selection.
 * @param body Immutable source.
 * @param picks Model-space edge picks.
 * @param kind Requested normal section.
 * @param sizes One common dimension or one per pick.
 * @param second Additional dimension for an asymmetric bevel.
 * @param flip Reversed side priority.
 * @return Closed candidate or an invalid handle on unsupported input.
 */
Body Edit(
    const Body&             body,
    std::span<const Point>  picks,
    BlendKind               kind,
    std::span<const double> sizes,
    double                  second = 0.,
    bool                    flip   = false) {
    if (sizes.size() != 1 && sizes.size() != picks.size()) {
        return {};
    }
    const auto at = [&](std::size_t i) {
        return std::pair{picks[i], sizes.size() == 1 ? sizes[0] : sizes[i]};
    };
    return EditSelections(body, picks.size(), at, kind, second, flip);
}

}

/**
 * @brief Computes a regularized operation on two retained inputs.
 * @param a First solid.
 * @param b Second solid.
 * @param op Material selection.
 * @return Checked pieces, an empty list for no material, or no value on refusal.
 */
std::optional<std::vector<HeldBody>>
HeldKernel::Boolean(const HeldBody& a, const HeldBody& b, BoolOp op) {
    auto parts = Solid::Boolean(a.Native(), b.Native(), op);
    if (!parts) {
        return {};
    }
    std::vector<HeldBody> result;
    result.reserve(parts->size());
    for (auto& part : *parts) {
        if (&part.Shell() == &a.Native().Shell()) {
            result.push_back(a);
        } else if (&part.Shell() == &b.Native().Shell()) {
            result.push_back(b);
        } else {
            auto held = Hold(std::move(part));
            if (!held) {
                return {};
            }
            result.push_back(std::move(*held));
        }
    }
    if (WorkScope::Cancelled()) {
        return {};
    }
    return result;
}

/**
 * @brief Unites a nonempty selection of retained solids.
 * @param bodies Immutable operands.
 * @return All verified material components or no value on failure.
 */
std::optional<std::vector<HeldBody>> HeldKernel::UnionAll(std::span<const HeldBody> bodies) {
    if (WorkScope::Cancelled()) {
        return {};
    }
    std::vector<Body> inputs;
    inputs.reserve(bodies.size());
    std::unordered_map<const Boundary*, const HeldBody*> known;
    known.reserve(bodies.size());
    for (const auto& held : bodies) {
        inputs.push_back(held.Native());
        known.try_emplace(&held.Native().Shell(), &held);
    }
    auto parts = Solid::UnionAll(inputs);
    if (!parts) {
        return {};
    }
    std::vector<HeldBody> result;
    result.reserve(parts->size());
    for (auto& part : *parts) {
        const auto original = known.find(&part.Shell());
        if (original != known.end()) {
            result.push_back(*original->second);
        } else {
            result.push_back(HeldBody(std::move(part)));
        }
    }
    if (WorkScope::Cancelled()) {
        return {};
    }
    return result;
}

/**
 * @brief Rounds the selected edges using a common radius.
 * @param body Immutable input.
 * @param picks Model-space points near visible edges.
 * @param radius Positive rolling radius.
 * @return Inspected native body or no value on failure.
 */
std::optional<HeldBody>
HeldKernel::Fillet(const HeldBody& body, std::span<const glm::dvec3> picks, double radius) {
    return Hold(Edit(body.Native(), picks, BlendKind::ROUND, std::span(&radius, 1)));
}

/**
 * @brief Rounds the selected edges using the distance between contact rails.
 * @param body Immutable input.
 * @param picks Model-space points near visible edges.
 * @param chord Positive chord length.
 * @return Inspected native body or no value on failure.
 */
std::optional<HeldBody>
HeldKernel::FilletChord(const HeldBody& body, std::span<const glm::dvec3> picks, double chord) {
    return Hold(Edit(body.Native(), picks, BlendKind::CHORD, std::span(&chord, 1)));
}

/**
 * @brief Bevels the selected edges equally on both sides.
 * @param body Immutable input.
 * @param picks Model-space points near visible edges.
 * @param distance Positive setback.
 * @return Inspected native body or no value on failure.
 */
std::optional<HeldBody>
HeldKernel::Chamfer(const HeldBody& body, std::span<const glm::dvec3> picks, double distance) {
    return Hold(Edit(body.Native(), picks, BlendKind::CHAMFER, std::span(&distance, 1)));
}

/**
 * @brief Assigns one rolling radius to each selected edge.
 * @param body Immutable input.
 * @param picks Model-space points near visible edges.
 * @param radii Positive radii in pick order.
 * @return Inspected native body or no value on failure.
 */
std::optional<HeldBody> HeldKernel::FilletEach(
    const HeldBody&             body,
    std::span<const glm::dvec3> picks,
    std::span<const double>     radii) {
    if (radii.size() != picks.size()) {
        return {};
    }
    return Hold(Edit(body.Native(), picks, BlendKind::ROUND, radii));
}

/**
 * @brief Assigns ordered point and radius pairs to one checked rolling-ball edit.
 * @param body Immutable input.
 * @param edges Model-space picks paired with radii in the open interval (1e-6, 1e6).
 * @return Inspected solid or no value on refusal or cancellation.
 */
std::optional<HeldBody> HeldKernel::FilletRadii(
    const HeldBody&                                body,
    std::span<const std::pair<glm::dvec3, double>> edges) {
    if (edges.empty() || edges.size() > 1000) {
        return {};
    }
    const auto at = [&](std::size_t i) { return edges[i]; };
    auto       result =
        Hold(EditSelections(body.Native(), edges.size(), at, BlendKind::ROUND, 0., false));
    if (WorkScope::Cancelled()) {
        return {};
    }
    return result;
}

/**
 * @brief Bevels with a second setback or a face angle.
 * @param body Immutable input.
 * @param picks Model-space points near visible edges.
 * @param distance Positive first setback.
 * @param kind DISTANCES or ANGLE.
 * @param second Second setback or angle in radians.
 * @param flip Reverse face priority.
 * @return Inspected native body or no value on failure.
 */
std::optional<HeldBody> HeldKernel::ChamferSides(
    const HeldBody&             body,
    std::span<const glm::dvec3> picks,
    double                      distance,
    BlendKind                   kind,
    double                      second,
    bool                        flip) {
    if ((kind != BlendKind::DISTANCES && kind != BlendKind::ANGLE) ||
        !(second > 0. && std::isfinite(second))) {
        return {};
    }
    return Hold(Edit(body.Native(), picks, kind, std::span(&distance, 1), second, flip));
}

/**
 * @brief Cuts a conical chamfer in the end of a cylindrical shaft or bore.
 * @param body Immutable input.
 * @param end Crest and end plane dimensions.
 * @return Inspected native body or no value on failure.
 */
std::optional<HeldBody> HeldKernel::ChamferEnd(const HeldBody& body, const EndChamfer& end) {
    return Hold(Solid::ChamferEnd(body.Native(), end));
}

}
