/**
 * @file run-on.cc
 * @brief Tests analytic faces, boundary loops and rational hulls against drilling run-on.
 * @details C++20 adaptation of SolidCraft kernel-solidcore cylinder_clear. See solid/NOTICE.
 */

#include "held-body.h"
#include "solid/topo/ball-form.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace XOS::TS::Solid {

namespace {

using Point  = glm::dvec3;
using Bounds = std::pair<Point, Point>;

constexpr double kParallel = 1.e-9;
constexpr double kInfinity = std::numeric_limits<double>::infinity();

/**
 * @brief Checks a Cartesian point or direction.
 * @param v Candidate triple.
 * @return True for finite components.
 */
bool Finite(Point v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

/**
 * @brief Normalizes a column direction or support normal.
 * @param v Raw direction.
 * @return Unit direction for a resolved magnitude.
 */
std::optional<Point> Unit(Point v) noexcept {
    const double length = glm::length(v);
    if (!(length > 1.e-12 && std::isfinite(length))) {
        return {};
    }
    return v / length;
}

/**
 * @brief Checks the two corners before a box may exclude a face.
 * @param box Candidate extents.
 * @return True for nonempty ordered ranges with finite endpoints.
 */
bool Valid(const Bounds& box) noexcept {
    const auto& [lo, hi] = box;
    return Finite(lo) && Finite(hi) && lo.x <= hi.x && lo.y <= hi.y && lo.z <= hi.z;
}

/**
 * @brief Enlarges a box by an absolute position tolerance.
 * @param box Finite closed bounds.
 * @param pad Isotropic distance.
 * @return Enlarged bounds.
 */
Bounds Inflated(const Bounds& box, double pad) noexcept {
    return {box.first - pad, box.second + pad};
}

/**
 * @brief Bounds all points of a positive-weight rational curve or tensor.
 * @param controls Homogeneous points in world coordinates.
 * @return Euclidean control hull box or no proof.
 */
std::optional<Bounds> Hull(std::span<const glm::dvec4> controls) noexcept {
    if (controls.empty()) {
        return {};
    }
    Bounds bounds{Point(kInfinity), Point(-kInfinity)};
    for (const auto h : controls) {
        if (!(h.w > 0. && std::isfinite(h.w))) {
            return {};
        }
        const auto p = Point(h) / h.w;
        if (!Finite(p)) {
            return {};
        }
        bounds.first  = glm::min(bounds.first, p);
        bounds.second = glm::max(bounds.second, p);
    }
    return bounds;
}

/**
 * @brief Accumulates all outer and inner loops with individual edge and vertex tolerances.
 * @param held Inspected solid.
 * @param face Native face index.
 * @return Enclosure of the complete trim boundary or no proof.
 */
std::optional<Bounds> LoopBox(const HeldBody& held, std::size_t face) noexcept {
    const auto& body  = held.Native();
    const auto& shell = body.Shell();
    const auto& g     = shell.geometry_;
    Bounds      box{Point(kInfinity), Point(-kInfinity)};
    for (const auto& loop : body.FaceLoops(face)) {
        for (const auto& use :
             std::span<const EdgeUse>(shell.uses_).subspan(loop.first_, loop.size_)) {
            const auto tolerance = body.EdgeTolerance(use.edge_);
            const auto radius    = held.VertexTolerance(use.vertex_);
            if (!tolerance || !radius || !std::isfinite(*tolerance) || !std::isfinite(*radius) ||
                *tolerance < 0. || *radius < 0.) {
                return {};
            }
            const Point p = shell.vertices_[use.vertex_];
            Bounds      edge;
            if (g && g->curves_[use.edge_]) {
                const auto curve = Hull(g->curves_[use.edge_]->Controls());
                if (!curve) {
                    return {};
                }
                edge = *curve;
            } else {
                const auto& q = shell.vertices_[shell.uses_[use.next_].vertex_];
                edge          = {glm::min(p, q), glm::max(p, q)};
            }
            /*
             * A closed loop visits both endpoints once. The edge and
             * vertex boxes keep their own tolerances before union.
             */
            const double pad = *tolerance;
            box.first        = glm::min(box.first, glm::min(edge.first - pad, p - *radius));
            box.second       = glm::max(box.second, glm::max(edge.second + pad, p + *radius));
        }
    }
    if (!Valid(box)) {
        return {};
    }
    return box;
}

/**
 * @brief Bounds a finite cylindrical wall over the axial range of its boundary.
 * @param base Center of the generating circle.
 * @param axis Unit cylinder axis.
 * @param radius Circular radius.
 * @param rim Complete boundary enclosure.
 * @return Enclosing world box of the axial slice or no proof.
 */
std::optional<Bounds> Slice(Point base, Point axis, double radius, const Bounds& rim) noexcept {
    double lo = kInfinity, hi = -kInfinity;
    for (const double x : {rim.first.x, rim.second.x}) {
        for (const double y : {rim.first.y, rim.second.y}) {
            for (const double z : {rim.first.z, rim.second.z}) {
                const double v = glm::dot(Point(x, y, z) - base, axis);
                if (!std::isfinite(v)) {
                    return {};
                }
                lo = std::min(lo, v);
                hi = std::max(hi, v);
            }
        }
    }
    Bounds box;
    for (int i = 0; i < 3; ++i) {
        const double p = base[i] + lo * axis[i];
        const double q = base[i] + hi * axis[i];
        const double r = radius * std::sqrt(std::max(0., 1. - axis[i] * axis[i]));
        box.first[i]   = std::min(p, q) - r;
        box.second[i]  = std::max(p, q) + r;
    }
    if (!Valid(box)) {
        return {};
    }
    return box;
}

/**
 * @brief Applies the same normalized column and record tolerance to every support.
 */
class Clearance {
public:

    /**
     * @brief Caches the normalized axis and the top point for the complete boundary walk.
     * @param body Immutable solid.
     * @param column Column with a normalized direction and combined margin.
     * @param zone Body record tolerance only.
     */
    Clearance(const HeldBody& body, const RunOnColumn& column, double zone) noexcept
        : body_(body),
          column_(column),
          top_(column.origin_ + column.normal_ * column.top_),
          zone_(zone) {
    }

    /**
     * @brief Attempts analytic clearance, followed by a certified control hull.
     * @param face Index of a face owned by the snapshot.
     * @return True only when at least one test excludes the whole face.
     */
    bool Clear(std::size_t face) const noexcept {
        const auto& shell = body_.Native().Shell();
        const auto& g     = shell.geometry_;
        if (!g) {
            return Plane(shell.faces_[face].plane_, face);
        }
        const auto& support = g->surfaces_[face];
        if (const auto* plane = std::get_if<PlaneForm>(support.Form())) {
            return Plane(*plane, face);
        }
        if (g->ball_) {
            if (const auto sphere = g->ball_->Support();
                sphere && Sphere(sphere->origin_, sphere->radius_)) {
                return true;
            }
        } else if (const auto* cylinder = support.CylinderSupport()) {
            if (Cylinder(*cylinder, face)) {
                return true;
            }
        } else if (const auto* form = std::get_if<AxialForm>(support.Form())) {
            if (form->kind_ == AxialKind::SPHERE && Sphere(form->origin_, form->radius_)) {
                return true;
            }
            if (form->kind_ == AxialKind::TORUS &&
                Sphere(form->origin_, form->radius_ + form->end_radius_)) {
                return true;
            }
        }
        const auto* net = support.ControlNet();
        if (!net) {
            return false;
        }
        const auto box = Hull(net->controls_);
        return box && Outside(*box);
    }

private:

    /**
     * @brief Checks both padded box separation and the extreme plane height.
     * @param box Complete face enclosure.
     * @return True for a separated box or a face no higher than the excluded portion.
     */
    bool Outside(const Bounds& box) const noexcept {
        if (!Valid(box)) {
            return false;
        }
        const auto expanded = Inflated(box, column_.margin_);
        if (Valid(expanded)) {
            for (int i = 0; i < 3; ++i) {
                if (expanded.second[i] < column_.column_min_[i] ||
                    expanded.first[i] > column_.column_max_[i]) {
                    return true;
                }
            }
        }
        const auto padded = Inflated(box, zone_);
        if (!Valid(padded)) {
            return false;
        }
        Point extreme;
        for (int i = 0; i < 3; ++i) {
            extreme[i] = column_.normal_[i] >= 0. ? padded.second[i] : padded.first[i];
        }
        const double height = glm::dot(extreme - column_.origin_, column_.normal_);
        return std::isfinite(height) && height <= column_.plane_limit_;
    }

    /**
     * @brief Tests the swept disk against an infinite plane before inspecting its trims.
     * @param plane Affine supporting plane.
     * @param face Boundary face id.
     * @return True for a plane or its complete trimmed region outside the query.
     */
    bool Plane(const PlaneForm& plane, std::size_t face) const noexcept {
        if (const auto n = Unit(glm::cross(plane.du_, plane.dv_))) {
            const double start  = glm::dot(*n, column_.origin_ - plane.origin_);
            const double end    = glm::dot(*n, top_ - plane.origin_);
            const double tilt   = glm::length(glm::cross(*n, column_.normal_));
            const double spread = column_.radius_ * tilt;
            if (std::min(start, end) - spread > column_.margin_ ||
                std::max(start, end) + spread < -column_.margin_) {
                return true;
            }
            if (tilt <= kParallel) {
                const double height = glm::dot(plane.origin_ - column_.origin_, column_.normal_);
                if (std::isfinite(height) && height + zone_ <= column_.plane_limit_) {
                    return true;
                }
            }
        }
        const auto box = LoopBox(body_, face);
        return box && Outside(*box);
    }

    /**
     * @brief Compares the cylinder and column axes before testing the finite slice.
     * @param form Analytic circular wall.
     * @param face Boundary face id.
     * @return True if the wall stays clear of the clipped column.
     */
    bool Cylinder(const AxialForm& form, std::size_t face) const noexcept {
        const auto axis = Unit(glm::cross(form.x_, glm::cross(form.z_, form.x_)));
        if (!axis || !(form.radius_ > 0. && std::isfinite(form.radius_))) {
            return false;
        }
        const Point  delta = form.origin_ - column_.origin_;
        const auto   cross = glm::cross(*axis, column_.normal_);
        const double tilt  = glm::length(cross);
        if (tilt <= kParallel) {
            const double distance = glm::length(glm::cross(delta, *axis));
            const double drift    = tilt * column_.top_;
            if (std::isfinite(distance) && std::isfinite(drift) &&
                ((distance - column_.radius_ - drift) - form.radius_ > column_.margin_ ||
                 form.radius_ - (distance + column_.radius_ + drift) > column_.margin_)) {
                return true;
            }
        } else if (const auto n = Unit(cross)) {
            const double gap = std::abs(glm::dot(delta, *n));
            if (std::isfinite(gap) && gap - form.radius_ - column_.radius_ > column_.margin_) {
                return true;
            }
        }
        if (const auto rim = LoopBox(body_, face)) {
            const auto box = Slice(form.origin_, *axis, form.radius_, *rim);
            return box && Outside(*box);
        }
        return false;
    }

    /**
     * @brief Tests the enclosing box of a sphere, spherical patch or torus.
     * @param center Support center.
     * @param radius Outer sphere radius.
     * @return True for a clear enclosure.
     */
    bool Sphere(Point center, double radius) const noexcept {
        return radius >= 0. && std::isfinite(radius) && Outside({center - radius, center + radius});
    }

    /**
     * @brief Borrowed immutable data and precomputed column endpoint.
     */
    const HeldBody&    body_;
    const RunOnColumn& column_;
    Point              top_;
    double             zone_;
};

}

/**
 * @brief Verifies finite drilling parameters and requires clearance on every face.
 * @param column Clipped drill axis and margin in model units.
 * @return False on invalid input or an unresolved face.
 */
bool HeldBody::FacesClearOfRunOn(const RunOnColumn& column) const noexcept {
    if (!body_ || !Valid({column.column_min_, column.column_max_}) || !Finite(column.origin_) ||
        !(column.radius_ > 0. && std::isfinite(column.radius_)) ||
        !(column.top_ > 0. && std::isfinite(column.top_)) ||
        !(column.plane_limit_ >= 0. && std::isfinite(column.plane_limit_)) ||
        !(column.margin_ > 0. && std::isfinite(column.margin_))) {
        return false;
    }
    const auto direction = Unit(column.normal_);
    if (!direction) {
        return false;
    }
    const double zone       = UniformTolerance();
    auto         normalized = column;
    normalized.normal_      = *direction;
    normalized.margin_ += zone;
    if (!(zone >= 0.) || !std::isfinite(normalized.margin_)) {
        return false;
    }
    const Clearance query(*this, normalized, zone);
    for (std::size_t i = 0; i < body_.Shell().faces_.size(); ++i) {
        if (!query.Clear(i)) {
            return false;
        }
    }
    return true;
}

}
