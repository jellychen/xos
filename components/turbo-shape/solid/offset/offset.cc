/**
 * @file offset.cc
 * @brief Constructs replacement planes and axial profiles for local edits.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "offset.h"

#include "intersection.h"
#include "solid/blend/rounded-stock.h"
#include "solid/construct/revolve.h"
#include "solid/topo/periodic-turn.h"
#include "solid/topo/round-profile.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {

using Point = glm::dvec3;
using Flags = std::vector<std::uint8_t>;

/**
 * @brief Checks the signed distance contract.
 * @param value Requested offset.
 * @return True for a finite nonzero supported distance.
 */
bool ValidDistance(double value) noexcept {
    return value != 0. && std::abs(value) <= 1e6;
}

/**
 * @brief Selects complete physical supports on a native full turn.
 * @param body Source solid.
 * @param faces Selected source indices.
 * @return One flag per chart or an empty selection on error.
 */
Flags Selection(const Body& body, std::span<const std::size_t> faces) {
    const auto size = body.Shell().faces_.size();
    if (faces.empty() || faces.size() > size) {
        return {};
    }
    Flags flags(size);
    for (auto f : faces) {
        if (f >= size || flags[f]) {
            return {};
        }
        flags[f] = 1;
    }
    if (Detail::ReadCompleteRoundProfile(body)) {
        if (body.Shell().geometry_->turn_) {
            Flags split{flags[0], flags[2], flags[1], flags[1]};
            if (size == 4) {
                split.insert(split.end(), 2, flags[3]);
            }
            return split;
        }
        for (std::size_t i = 2; i < size; i += 2) {
            flags[i] = flags[i + 1] = flags[i] || flags[i + 1];
        }
    }
    return flags;
}

/**
 * @brief Finds the outward normal of a planar shell chart.
 * @param plane Oriented frame.
 * @return Normalized cross product.
 */
Point Normal(const PlaneForm& plane) noexcept {
    return glm::normalize(glm::cross(plane.du_, plane.dv_));
}

/**
 * @brief Collects the supports in boundary order.
 * @param body Source polyhedron.
 * @return One plane per face.
 */
std::vector<PlaneForm> Supports(const Body& body) {
    std::vector<PlaneForm> planes;
    planes.reserve(body.Shell().faces_.size());
    for (const auto& face : body.Shell().faces_) {
        planes.push_back(face.plane_);
    }
    return planes;
}

/**
 * @brief Re-intersects an offset cone or tube with its two end planes.
 * @param profile Certified axial charts.
 * @param periodic Retain a single periodic chart for every cylindrical wall.
 * @param flags Flags of selected physical faces.
 * @param distance Signed offset.
 * @param wall Hold selected openings fixed and move their complement.
 * @return New axial body or an invalid candidate.
 */
Body RoundOffset(
    const Detail::RoundProfile& profile,
    bool                        periodic,
    const Flags&                flags,
    double                      distance,
    bool                        wall) {
    const auto&  a      = *profile.outer_;
    const auto   change = [&](std::size_t i) { return bool(flags[i]) != wall ? distance : 0.; };
    const double low = -change(0), high = a.height_ + change(1);
    const auto   slope = (a.end_radius_ - a.radius_) / a.height_;
    const auto   delta = change(2) * std::hypot(1., slope);
    const double first = a.radius_ + low * slope + delta,
                 last  = a.end_radius_ + change(1) * slope + delta;
    const PlaneForm frame{a.origin_ + a.z_ * low, a.x_, glm::cross(a.z_, a.x_)};
    if (!(first > 0. && last > 0. && high > low)) {
        return {};
    }
    const double bore  = profile.inner_ ? profile.inner_->radius_ : 0.;
    const double inner = profile.inner_ ? bore - change(4) : 0.;
    if (profile.inner_ && !(inner > 0. && first > inner)) {
        return {};
    }
    if (!wall) {
        if (periodic) {
            return Detail::PeriodicTurn::Create(
                std::array{
                    glm::dvec2(inner, 0.),
                    glm::dvec2(first, 0.),
                    glm::dvec2(first, high - low),
                    glm::dvec2(inner, high - low)},
                frame);
        }
        return profile.inner_ ? Tube(first, inner, high - low, frame)
                              : Frustum(first, last, high - low, frame);
    }

    /*
     * Walk the retained meridian once on each layer. The two end links lie
     * exactly on the open supports, even when low + (high - low) rounds away
     * from high. Multiple runs would produce disconnected solids.
     */
    const std::array<bool, 4> keep{!flags[0], !flags[2], !flags[1], profile.inner_ && !flags[4]};
    std::size_t               start = 0, runs = 0;
    for (std::size_t i = 0; i < keep.size(); ++i) {
        if (keep[i] && !keep[(i + 3) % 4]) {
            start = i;
            ++runs;
        }
    }
    if (runs != 1) {
        return {};
    }
    const PlaneForm base{a.origin_, a.x_, glm::cross(a.z_, a.x_)};
    if (!profile.inner_ && flags[0] && flags[1] && slope == 0.) {
        return Tube(std::max(first, a.radius_), std::min(first, a.radius_), a.height_, base);
    }
    using Meridian = std::array<glm::dvec2, 4>;
    const Meridian source{
        {{bore, 0.}, {a.radius_, 0.}, {a.end_radius_, a.height_}, {bore, a.height_}}
    };
    const Meridian target{
        {{inner, low}, {first, low}, {last, high}, {inner, high}}
    };
    std::array<glm::dvec2, 8> section;
    std::size_t               n = 1;
    while (keep[(start + n - 1) % 4]) {
        ++n;
    }
    for (std::size_t i = 0; i < n; ++i) {
        const auto v           = (start + i) % 4;
        section[i]             = source[v];
        section[2 * n - i - 1] = target[v];
    }
    return Revolve(std::span(section).first(2 * n), 2. * std::numbers::pi, base);
}

/**
 * @brief Offsets selected faces or the walls around selected openings.
 * @param body Immutable source.
 * @param faces Source face indices.
 * @param distance Signed thickness or distance.
 * @param wall Join the displaced layer at the selected openings.
 * @param sources Optional scratch storage for wall origins.
 * @return New validated body on success.
 */
Body Move(
    const Body&                  body,
    std::span<const std::size_t> faces,
    double                       distance,
    bool                         wall,
    std::vector<std::uint32_t>*  sources = nullptr) {
    if (!body || !ValidDistance(distance)) {
        return {};
    }
    const auto flags = Selection(body, faces);
    if (flags.empty() || (wall && std::ranges::all_of(flags, [](auto f) { return f != 0; }))) {
        return {};
    }
    if (const auto profile = Detail::ReadCompleteRoundProfile(body)) {
        return RoundOffset(*profile, bool(body.Shell().geometry_->turn_), flags, distance, wall);
    }
    if (!wall && faces.size() == 1) {
        if (const auto stock = Detail::ReadRoundedStock(body)) {
            const auto& geometry = *body.Shell().geometry_;
            const auto* plane    = std::get_if<PlaneForm>(geometry.surfaces_[faces.front()].Form());
            const int   axis     = stock->axis_;
            if (!plane || glm::cross(plane->du_, plane->dv_)[axis] == 0.) {
                return {};
            }
            const bool upper = plane->origin_[axis] == stock->high_[axis];
            return stock->Resize(
                axis, upper, plane->origin_[axis] + (upper ? distance : -distance));
        }
    }
    if (body.Shell().geometry_) {
        return {};
    }
    auto planes = Supports(body);
    for (std::size_t i = 0; i < planes.size(); ++i) {
        if (bool(flags[i]) != wall) {
            planes[i].origin_ += distance * Normal(planes[i]);
        }
    }
    return Detail::RebuildPlanes(
        body,
        planes,
        wall ? std::span<const std::uint8_t>(flags) : std::span<const std::uint8_t>{},
        distance < 0.,
        sources);
}

/**
 * @brief Drafts a cone or bore about its neutral circle.
 * @param profile Input axial supports.
 * @param flags Selection in chart order.
 * @param origin Neutral point.
 * @param normal Unit neutral normal.
 * @param pull Unit withdrawal direction.
 * @param angle Signed draft.
 * @return A recertified frustum or hollow revolution.
 */
Body RoundDraft(
    const Detail::RoundProfile& profile,
    const Flags&                flags,
    Point                       origin,
    Point                       normal,
    Point                       pull,
    double                      angle) {
    const auto& a     = *profile.outer_;
    const auto  sense = glm::dot(a.z_, pull);
    if (flags[0] || flags[1] || std::abs(sense) < 1. - 1e-9 ||
        std::abs(glm::dot(a.z_, normal)) < 1e-12) {
        return {};
    }
    const auto      hinge = glm::dot(origin - a.origin_, normal) / glm::dot(a.z_, normal);
    const PlaneForm base{a.origin_, a.x_, glm::cross(a.z_, a.x_)};
    const double    turn   = sense > 0. ? angle : -angle;
    const double    slope  = (a.end_radius_ - a.radius_) / a.height_;
    const double    radius = a.radius_ + slope * hinge;
    const auto      tilt   = std::atan(slope) - turn;
    if (flags[2] && (!(radius > 0.) || std::abs(tilt) >= std::numbers::pi / 2.)) {
        return {};
    }
    const auto first = flags[2] ? radius - std::tan(tilt) * hinge : a.radius_;
    const auto last  = flags[2] ? radius + std::tan(tilt) * (a.height_ - hinge) : a.end_radius_;
    if (!profile.inner_) {
        return first > 0. && last > 0. ? Frustum(first, last, a.height_, base) : Body{};
    }
    const auto inner = profile.inner_->radius_;
    const auto rate  = flags[4] ? std::tan(turn) : 0.;
    const auto low = inner - hinge * rate, high = inner + (a.height_ - hinge) * rate;
    if (!(low > 0. && high > 0. && first > low && last > high)) {
        return {};
    }
    const std::array<glm::dvec2, 4> section{
        {{low, 0.}, {first, 0.}, {last, a.height_}, {high, a.height_}}
    };
    return Revolve(section, 2. * std::numbers::pi, base);
}

}

/**
 * @brief Offsets supports and intersects their neighbors without changing planar incidence.
 * @param body Immutable input solid.
 * @param faces Unique face indices in this snapshot.
 * @param distance Signed outward distance in model units.
 * @return An independent solid or an invalid body on refusal.
 */
Body OffsetFaces(const Body& body, std::span<const std::size_t> faces, double distance) {
    return Move(body, faces, distance, false);
}

/**
 * @brief Rotates a supporting plane and translates it in world coordinates.
 * @param body Immutable input solid.
 * @param face Face index in this snapshot.
 * @param translate Translation applied after rotation.
 * @param origin Point on the rotation axis.
 * @param axis Direction of positive rotation.
 * @param angle Rotation in radians.
 * @return The original on invariant support, an edited solid or an invalid body.
 */
Body TransformFace(
    const Body& body,
    std::size_t face,
    glm::dvec3  translate,
    glm::dvec3  origin,
    glm::dvec3  axis,
    double      angle) {
    const auto length = glm::length(axis);
    if (!body || body.Shell().geometry_ || face >= body.Shell().faces_.size() ||
        !std::isfinite(angle) || !std::isfinite(glm::length(translate)) ||
        !std::isfinite(glm::length(origin)) || !(length > 0. && std::isfinite(length))) {
        return {};
    }
    axis /= length;
    const auto c = std::cos(angle), s = std::sin(angle);
    const auto rotate = [&](Point v) {
        return c * v + s * glm::cross(axis, v) + (1. - c) * glm::dot(axis, v) * axis;
    };
    auto       planes = Supports(body);
    auto&      plane  = planes[face];
    const auto n      = Normal(plane);
    const auto offset = plane.origin_ - origin;
    const auto delta  = rotate(offset) - offset + translate;
    if (glm::length(rotate(n) - n) < 1e-14 && std::abs(glm::dot(n, delta)) < 1e-14) {
        return body;
    }
    // SmBrep::LocalOperation reverses U when the support normals oppose.
    const auto u = rotate(plane.du_);
    plane        = {plane.origin_ + delta, glm::dot(n, rotate(n)) < 0. ? -u : u, rotate(plane.dv_)};
    return Detail::RebuildPlanes(body, planes, {}, false);
}

/**
 * @brief Tilts walls inward along a pull direction while preserving their neutral sections.
 * @param body Immutable input solid.
 * @param faces Unique face indices in this snapshot.
 * @param origin Point on the neutral plane.
 * @param normal Neutral plane normal.
 * @param pull Direction of withdrawal.
 * @param angle Signed draft in radians.
 * @return An independent solid or an invalid body on refusal.
 */
Body Draft(
    const Body&                  body,
    std::span<const std::size_t> faces,
    glm::dvec3                   origin,
    glm::dvec3                   normal,
    glm::dvec3                   pull,
    double                       angle) {
    if (!body) {
        return {};
    }
    const auto flags = Selection(body, faces);
    if (flags.empty() ||
        !(std::abs(angle) > 0. && std::abs(angle) < std::numbers::pi / 2. - .001) ||
        !(glm::length(normal) > 1e-12 && glm::length(pull) > 1e-12) ||
        !(std::abs(origin.x) <= 1e9 && std::abs(origin.y) <= 1e9 && std::abs(origin.z) <= 1e9)) {
        return {};
    }
    normal = glm::normalize(normal);
    pull   = glm::normalize(pull);
    if (!(std::abs(glm::dot(normal, pull)) >= 1e-12)) {
        return {};
    }
    if (const auto profile = Detail::ReadCompleteRoundProfile(body)) {
        return RoundDraft(*profile, flags, origin, normal, pull, angle);
    }
    if (body.Shell().geometry_) {
        return {};
    }
    auto planes = Supports(body);
    for (auto f : faces) {
        auto&      plane = planes[f];
        const auto n     = Normal(plane);
        const auto m     = normal - n * glm::dot(n, normal);
        if (std::abs(glm::dot(n, pull)) > 1e-6 || glm::length(m) < 1e-8) {
            return {};
        }

        /*
         * The hinge is the intersection of the face and neutral planes.
         * With an oblique pull the rotation angle differs from the draft.
         */
        const auto hinge =
            plane.origin_ + m * (glm::dot(origin - plane.origin_, normal) / glm::dot(m, normal));
        const auto lean = glm::normalize(m);
        const auto sine = std::sin(angle) / glm::dot(lean, pull);
        if (!(std::abs(sine) < 1.)) {
            return {};
        }
        const auto turned = n * std::sqrt(1. - sine * sine) + lean * sine;
        const auto axis   = glm::cross(n, lean);
        plane             = {hinge, axis, glm::cross(turned, axis)};
    }
    return Detail::RebuildPlanes(body, planes, {}, false);
}

/**
 * @brief Builds a single connected wall with openings on the original supports.
 * @param body Immutable input solid.
 * @param open Unique indices of faces to open. At least one opening is required.
 * @param thickness Signed thickness along the outward normal.
 * @return An independent solid or an invalid body on refusal.
 */
Body Shell(const Body& body, std::span<const std::size_t> open, double thickness) {
    return Detail::OffsetShell(body, open, thickness, nullptr);
}

/**
 * @brief Creates a shell with the generating face id of each planar output.
 * @param body Source solid.
 * @param open Removed face indices.
 * @param distance Signed displacement.
 * @param sources Optional temporary list of original face ids in output order.
 * @return Validated wall or an invalid body.
 */
Body Detail::OffsetShell(
    const Body&                  body,
    std::span<const std::size_t> open,
    double                       distance,
    std::vector<std::uint32_t>*  sources) {
    return Move(body, open, distance, true, sources);
}

/**
 * @brief Thickens a planar region with its interior loops.
 * @param sheet Planar sheet in its local frame.
 * @param thickness Signed thickness along the outward normal.
 * @param symmetric Center the wall on the input plane.
 * @return An independent solid or an invalid body on refusal.
 */
Body Thicken(const Region& sheet, double thickness, bool symmetric) {
    if (!ValidDistance(thickness)) {
        return {};
    }
    if (!symmetric) {
        return Extrude(sheet, thickness);
    }
    auto centered = sheet;
    centered.frame_.origin_ -= .5 * thickness * Normal(sheet.frame_);
    return Extrude(centered, thickness);
}

/**
 * @brief Thickens a planar disk or annulus.
 * @param sheet Planar sheet in its local frame.
 * @param thickness Signed thickness along the outward normal.
 * @param symmetric Center the wall on the input plane.
 * @return An independent solid or an invalid body on refusal.
 */
Body Thicken(const CircularSheet& sheet, double thickness, bool symmetric) {
    if (!sheet || !ValidDistance(thickness)) {
        return {};
    }
    auto         base   = sheet.plane_;
    const double height = std::abs(thickness);
    base.origin_ += Normal(base) * (symmetric ? -.5 * height : std::min(0., thickness));
    return sheet.inner_radius_ ? Tube(sheet.radius_, sheet.inner_radius_, height, base)
                               : Cylinder(sheet.radius_, height, base);
}

}
