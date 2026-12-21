/**
 * @file support.cc
 * @brief Constructs reference geometry on untrimmed analytic surfaces.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "support.h"
#include "points.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
using Point            = glm::dvec3;
constexpr double kZone = 1.e-5;

/**
 * @brief Finds an analytic carrier without inferring one from samples.
 * @param surface Reference surface.
 * @return Borrowed primitive or tagged cylindrical or conical chart.
 */
const AxialForm* Carrier(const Surface& surface) noexcept {
    if (const auto* a = std::get_if<AxialForm>(surface.Form())) {
        return a;
    }
    return surface.LinearSupport();
}

/**
 * @brief Checks that a constructed position is representable.
 * @param p World point.
 * @return True if every coordinate is finite.
 */
bool Valid(Point p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

/**
 * @brief Selects a radial unit vector away from an ambiguous axis or tube centre.
 * @param v Radial displacement.
 * @return Direction only if the point is outside the zone.
 */
std::optional<Point> Radial(Point v) noexcept {
    return glm::length(v) > kZone ? UnitDirection(v) : std::nullopt;
}

/**
 * @brief Constructs a normal line to a circle or sphere given its local centre.
 * @param centre World centre.
 * @param v Displacement to the query.
 * @param radius Radius of the section.
 * @return A finite foot and outward unit vector.
 */
std::optional<DatumLine> RoundFoot(Point centre, Point v, double radius) noexcept {
    const auto u = Radial(v);
    if (!u) {
        return {};
    }
    const auto p = centre + radius * *u;
    if (!Valid(p)) {
        return {};
    }
    return DatumLine{p, *u};
}
}

/**
 * @brief Finds the oriented axis of a cylinder, cone or torus.
 * @param surface Analytic support or tagged linear-radius chart.
 * @return Axis pointing away from the apex for a cone, otherwise the native axis.
 */
std::optional<DatumLine> SurfaceAxis(const Surface& surface) noexcept {
    const auto* a = Carrier(surface);
    if (!a || a->kind_ == AxialKind::SPHERE) {
        return {};
    }
    if (a->kind_ == AxialKind::TORUS || a->radius_ == a->end_radius_) {
        return DatumLine{a->origin_, a->z_};
    }
    const auto delta = a->end_radius_ - a->radius_;
    const auto apex  = a->origin_ - a->z_ * (a->radius_ / delta * a->height_);
    if (!Valid(apex)) {
        return {};
    }
    return DatumLine{apex, delta > 0. ? a->z_ : -a->z_};
}

/**
 * @brief Queries the unique centre of a sphere or ring torus.
 * @param surface Analytic support or tagged linear-radius chart.
 * @return Centre when defined.
 */
std::optional<glm::dvec3> SurfaceCentre(const Surface& surface) noexcept {
    const auto* a = Carrier(surface);
    if (!a || a->kind_ == AxialKind::LINEAR) {
        return {};
    }
    return a->origin_;
}

/**
 * @brief Projects onto the full analytic support, independently of face trims.
 * @param surface Analytic support or tagged linear-radius chart.
 * @param point World query point.
 * @return Foot with its outward normal, or no value for ambiguous feet.
 */
std::optional<DatumLine> SurfaceFootAndNormal(const Surface& surface, glm::dvec3 point) noexcept {
    if (!Valid(point)) {
        return {};
    }
    if (const auto* plane = std::get_if<PlaneForm>(surface.Form())) {
        const auto n = UnitDirection(glm::cross(plane->du_, plane->dv_));
        if (!n) {
            return {};
        }
        const auto foot = point - glm::dot(point - plane->origin_, *n) * *n;
        if (!Valid(foot)) {
            return {};
        }
        return DatumLine{foot, *n};
    }
    const auto* a = Carrier(surface);
    if (!a) {
        return {};
    }
    if (a->kind_ == AxialKind::SPHERE) {
        return RoundFoot(a->origin_, point - a->origin_, a->radius_);
    }
    const auto axis = SurfaceAxis(surface);
    if (!axis) {
        return {};
    }
    const auto v = point - axis->origin_, z = axis->direction_;
    const auto offset = z * glm::dot(v, z);
    const auto u      = Radial(v - offset);
    if (!u) {
        return {};
    }
    if (a->kind_ == AxialKind::TORUS) {
        const auto tube = a->origin_ + a->radius_ * *u;
        return RoundFoot(tube, point - tube, a->end_radius_);
    }
    if (a->radius_ == a->end_radius_) {
        const auto foot = a->origin_ + offset + a->radius_ * *u;
        if (!Valid(foot)) {
            return {};
        }
        return DatumLine{foot, *u};
    }
    /*
     * Resolve the closest point along the generator in the radial plane.
     * A projection behind the apex belongs to the opposite nappe.
     */
    const auto delta = std::abs(a->end_radius_ - a->radius_);
    const auto slant = std::hypot(delta, a->height_);
    const auto s = delta / slant, c = a->height_ / slant;
    const auto g     = c * z + s * *u;
    const auto along = glm::dot(v, g);
    const auto foot  = axis->origin_ + along * g;
    if (!(along > kZone && std::isfinite(slant) && Valid(foot))) {
        return {};
    }
    return DatumLine{foot, c * *u - s * z};
}

/**
 * @brief Finds the position facing a reference direction on the side of the pick.
 * @param surface Analytic support or tagged linear-radius chart.
 * @param at Pick determining side and level.
 * @param towards Reference direction.
 * @param angle Signed angular offset in radians.
 * @return Point on the selected generator, outer torus equator or sphere. A plane retains the pick.
 */
std::optional<glm::dvec3>
FacingPoint(const Surface& surface, glm::dvec3 at, glm::dvec3 towards, double angle) noexcept {
    if (!Valid(at) || !Valid(towards) || !std::isfinite(angle)) {
        return {};
    }
    if (std::get_if<PlaneForm>(surface.Form())) {
        return at;
    }
    const auto* a = Carrier(surface);
    const auto  t = UnitDirection(towards);
    if (!a || !t) {
        return {};
    }
    if (a->kind_ == AxialKind::SPHERE) {
        if (angle != 0.) {
            return {};
        }
        const auto p =
            a->origin_ + (glm::dot(*t, at - a->origin_) < 0. ? -a->radius_ : a->radius_) * *t;
        if (!Valid(p)) {
            return {};
        }
        return p;
    }
    const auto axis = SurfaceAxis(surface);
    if (!axis) {
        return {};
    }
    const auto z = axis->direction_, v = at - axis->origin_;
    const auto h = glm::dot(v, z);
    if (glm::length(glm::cross(*t, z)) * (50. + std::max(kZone, glm::length(v))) <= kZone) {
        return {};
    }
    const auto u = UnitDirection(*t - glm::dot(*t, z) * z);
    if (!u) {
        return {};
    }
    auto d = std::cos(angle) * *u + std::sin(angle) * glm::cross(z, *u);
    if (glm::dot(d, v - h * z) < 0.) {
        d = -d;
    }
    Point p;
    if (a->kind_ == AxialKind::TORUS) {
        p = a->origin_ + d * (a->radius_ + a->end_radius_);
    } else {
        const auto cone = a->radius_ != a->end_radius_;
        if (cone && !(h > kZone)) {
            return {};
        }
        const auto r = cone ? h * (std::abs(a->end_radius_ - a->radius_) / a->height_) : a->radius_;
        p            = axis->origin_ + h * z + r * d;
    }
    if (!Valid(p)) {
        return {};
    }
    return p;
}

}
