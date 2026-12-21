/**
 * @file helix-audit.cc
 * @brief Verifies screw walls from their actual tensor coefficients and incidence.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "helix-audit.h"
#include "sweep-profile.h"

#include "solid/nurbs/screw.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

namespace {

using Point   = glm::dvec3;
using Control = glm::dvec4;

/**
 * @brief Converts a weighted control to spatial coordinates.
 * @param p Positive rational control.
 * @return Model position.
 */
Point Position(Control p) {
    return Point(p) / p.w;
}

/**
 * @brief Recovers a meridian from a rotated chord without assuming any STEP face order.
 * @param shell Bound curves and oriented caps.
 * @param motion Receives a candidate motion for subsequent verification.
 * @param epsilon Minimum resolvable displacement.
 * @return True when the wall charts determine a usable axis.
 */
bool Recover(const Boundary& shell, ScrewMotion& motion, double epsilon) {
    const auto& g       = *shell.geometry_;
    const auto  missing = unsigned(shell.faces_.size());
    motion.inlet_ = motion.outlet_ = missing;
    for (unsigned i = 0; i < shell.faces_.size(); ++i) {
        if (const auto* net = std::get_if<Tensor>(g.surfaces_[i].Form())) {
            if (net->basis_[1].Degree() != 2 || g.reversed_[i]) {
                return false;
            }
            motion.angle_ = std::max(motion.angle_, net->basis_[1].Range().y);
            continue;
        }
        if (!std::get_if<PlaneForm>(g.surfaces_[i].Form())) {
            return false;
        }
        const auto use  = shell.loops_[shell.faces_[i].first_].first_;
        const auto side = g.sides_[shell.uses_[use].twin_];
        if (side == 0 && motion.inlet_ == missing) {
            motion.inlet_ = i;
        } else if (side == 1 && motion.outlet_ == missing) {
            motion.outlet_ = i;
        } else {
            return false;
        }
    }
    if (motion.inlet_ == missing || motion.outlet_ == missing || !(motion.angle_ > 0.)) {
        return false;
    }

    /*
     * The direction of a section chord loses both translations. Its
     * change under rotation is normal to the axis. Pick the strongest
     * change before the first half turn to fix the sign unambiguously.
     */
    const auto& cap     = shell.faces_[motion.inlet_];
    const auto  tangent = -glm::cross(cap.plane_.du_, cap.plane_.dv_);
    const auto& loop    = shell.loops_[cap.first_];
    double      score   = epsilon;
    for (unsigned i = 0; i < loop.size_; ++i) {
        const auto  edge = shell.uses_[loop.first_ + i].twin_;
        const auto  face = shell.loops_[shell.uses_[edge].loop_].face_;
        const auto* net  = std::get_if<Tensor>(g.surfaces_[face].Form());
        if (!net || net->basis_[1].Range().x != 0.) {
            return false;
        }
        const auto& row     = net->controls_;
        const auto  n       = net->basis_[0].Count();
        const auto  p       = Position(row.front());
        const auto  initial = Position(row[n - 1]) - p;
        for (std::size_t j = 2; j < net->basis_[1].Count(); j += 2) {
            const auto angle = net->basis_[1].Knots()[j + 2];
            if (!(angle > 0.) || angle > std::numbers::pi * .75) {
                break;
            }
            const auto q          = Position(row[j * n]);
            const auto delta      = Position(row[(j + 1) * n - 1]) - q - initial;
            const auto transverse = glm::dot(delta, tangent);
            const auto normal     = glm::cross(tangent, delta);
            const auto length     = glm::length(normal);
            if (!(std::min(std::abs(transverse), length) > score)) {
                continue;
            }

            /*
             * Intersect the start and rotated meridian planes. A radial
             * shift alters both radii but leaves this axis invariant.
             */
            score             = std::min(std::abs(transverse), length);
            const auto axis   = normal / std::copysign(length, transverse);
            const auto radial = glm::cross(tangent, axis);
            const auto radius =
                glm::dot(q - p, tangent) / std::tan(angle) - glm::dot(q - p, radial);
            motion.frame_ = {p - radius * radial, axis, radial};
            motion.rise_  = glm::dot(q - p, axis) / angle;
        }
    }
    return score > epsilon;
}

/**
 * @brief A common angle row recovered from a rational wall.
 */
struct Row {
    /**
     * @brief Rotated radial direction and rational angular weight.
     */
    Point  direction_;
    double weight_;

    /**
     * @brief Axial and radial displacements relative to the initial profile.
     */
    double lift_, shift_;
};

/**
 * @brief Recovers the common motion and proves strict transverse progress on each angular span.
 * @param net First tensor of a synchronized block.
 * @param frame Starting meridian, with the U axis along the screw.
 * @param base First generator control at zero turn.
 * @param rise Signed axial travel per radian.
 * @param epsilon Spatial resolution.
 * @param bounds Profile extent and accumulated angular bounds.
 * @param rows Receives one motion per row.
 * @return True for strictly advancing, regular sections off the axis.
 */
bool ReadRows(
    const Tensor&     net,
    const PlaneForm&  frame,
    Point             base,
    double            rise,
    double            epsilon,
    ScrewMotion&      bounds,
    std::vector<Row>& rows) {
    const auto& v     = net.basis_[1];
    const auto  knots = v.Knots();
    if (v.Degree() != 2 || v.Count() % 2 != 1) {
        return false;
    }
    const auto normal = glm::cross(frame.du_, frame.dv_);
    const auto start  = glm::dot(base - frame.origin_, frame.dv_);
    rows.clear();
    rows.reserve(v.Count());
    for (unsigned i = 0; i < v.Count(); ++i) {
        const auto a = knots[i + 1], b = knots[i + 2];
        if (!(i % 2 ? b > a && b - a <= std::numbers::pi / 4. + 1.e-12 : a == b)) {
            return false;
        }
        const auto angle     = .5 * (a + b);
        const auto weight    = std::cos(.5 * (b - a));
        const auto direction = std::cos(angle) * frame.dv_ + std::sin(angle) * normal;
        const auto p         = Position(net.controls_[i * net.basis_[0].Count()]) - frame.origin_;
        rows.push_back({direction, weight, rise * angle, weight * glm::dot(p, direction) - start});
    }
    for (unsigned i = 1; i < rows.size(); i += 2) {
        const auto half = .5 * (knots[i + 2] - knots[i + 1]);
        const auto a = rows[i - 1].shift_, b = rows[i + 1].shift_;
        const auto r           = bounds.radius_ + rows[i].shift_;
        const auto offsetError = .5 * std::abs(b - a) * std::tan(.5 * half);
        const auto minimum     = bounds.radius_ + std::min(a, b);
        if (!(minimum > offsetError + epsilon)) {
            return false;
        }
        const auto error = ScrewLiftError(half) + std::asin(offsetError / minimum);
        bounds.error_    = std::max(bounds.error_, error);

        /*
         * Each fixed height/radius travels between successive meridian
         * rays. Both control chords must advance along the normal of
         * every intermediate ray, even at the innermost radius. Then
         * any later section lies strictly beyond the earlier plane.
         */
        if (!(std::abs(.5 * (a + b) - rows[i].shift_) <= epsilon &&
              bounds.radius_ + std::min(a, b) > epsilon &&
              r * std::tan(half) * std::cos(2. * half) >
                  .5 * std::abs(b - a) * std::sin(2. * half) + 8. * epsilon)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Checks every homogeneous coefficient against its recovered section image.
 * @param net Wall being certified.
 * @param profile Original profile generator.
 * @param frame Starting meridian.
 * @param rows Common motion for the whole block.
 * @param epsilon Spatial resolution.
 * @return True for the same positive tensor product on the full chart.
 */
bool Matches(
    const Tensor&        net,
    const Curve&         profile,
    const PlaneForm&     frame,
    std::span<const Row> rows,
    double               epsilon) {
    if (net.basis_[0] != profile.Space()) {
        return false;
    }
    const auto   controls = profile.Controls();
    const double factor   = net.controls_.front().w / controls.front().w;
    unsigned     index    = 0;
    for (const auto& row : rows) {
        for (const auto p : controls) {
            const auto delta  = Position(p) - frame.origin_;
            const auto z      = glm::dot(delta, frame.du_);
            const auto r      = glm::dot(delta, frame.dv_);
            const auto target = frame.origin_ + (z + row.lift_) * frame.du_ +
                                ((r + row.shift_) / row.weight_) * row.direction_;
            const auto q = net.controls_[index++];
            if (!(std::abs(q.w / (p.w * row.weight_ * factor) - 1.) <= 1.e-13 &&
                  glm::distance(Position(q), target) <= epsilon)) {
                return false;
            }
        }
    }
    return true;
}

}

/**
 * @brief Proves separation of synchronized meridian sections from their bound tensor walls.
 * @param shell Closed shell with completed edge maps.
 * @param epsilon Spatial uncertainty of the candidate.
 * @return True only if the entire screw parameterization is injective within resolution.
 */
bool IsSeparatedHelix(const Boundary& shell, double epsilon) {
    const auto& g = *shell.geometry_;
    if (g.gap_ > epsilon || g.surfaces_.size() < 5) {
        return false;
    }
    ScrewMotion motion;
    const auto* base = std::get_if<PlaneForm>(g.surfaces_.front().Form());
    const auto* last = std::get_if<PlaneForm>(g.surfaces_.back().Form());
    const auto* tail = std::get_if<Tensor>(g.surfaces_[g.surfaces_.size() - 2].Form());
    if (base && last && g.reversed_.front() && !g.reversed_.back() && tail &&
        tail->basis_[1].Degree() == 2) {
        motion.frame_  = *base;
        motion.outlet_ = unsigned(g.surfaces_.size() - 1);
        motion.angle_  = tail->basis_[1].Range().y;
        if (!(motion.angle_ > 0.)) {
            return false;
        }
        motion.rise_ = glm::dot(last->origin_ - base->origin_, base->du_) / motion.angle_;
    } else if (!Recover(shell, motion, epsilon)) {
        return false;
    }
    const auto* first = &motion.frame_;
    const auto  total = motion.angle_, rise = motion.rise_;
    if (!(total > 0. && total < 10000. && std::abs(rise) > epsilon)) {
        return false;
    }
    std::vector<SweepRail> rails;
    if (!ReadSweepProfile(shell, motion.inlet_, *first, 2, rails, epsilon) || rails.empty() ||
        (g.surfaces_.size() - 2) % rails.size()) {
        return false;
    }
    auto& bounds = motion;
    for (const auto& rail : rails) {
        for (const auto p : rail.curve_.Controls()) {
            const auto delta = Position(p) - first->origin_;
            const auto z     = glm::dot(delta, first->du_);
            bounds.radius_   = std::min(bounds.radius_, glm::dot(delta, first->dv_));
            bounds.low_      = std::min(bounds.low_, z);
            bounds.high_     = std::max(bounds.high_, z);
        }
    }

    /*
     * Traverse by opposite uses rather than vertex numbering. At each
     * step all generators must reach the same angle and share both
     * traces with the neighboring generators of their own loop.
     */
    const auto        end   = unsigned(g.surfaces_.size() - 1);
    const auto        start = Position(rails.front().curve_.Controls().front());
    std::vector<bool> seen(g.surfaces_.size());
    std::vector<Row>  rows;
    double            angle = 0.;
    for (unsigned block = 1; block < end; block += unsigned(rails.size())) {
        const Basis* basis = nullptr;
        for (const auto& rail : rails) {
            const auto  edge = rail.edge_;
            const auto  loop = shell.uses_[edge].loop_;
            const auto  face = shell.loops_[loop].face_;
            const auto* net  = std::get_if<Tensor>(g.surfaces_[face].Form());
            if (!net || seen[face] || g.reversed_[face] || g.Band(face) ||
                shell.loops_[loop].size_ != 4 || g.sides_[edge] != 0) {
                return false;
            }
            seen[face]       = true;
            const auto right = shell.uses_[edge].next_;
            const auto upper = shell.uses_[right].next_;
            if (g.sides_[right] != 3 || g.sides_[upper] != 1 ||
                shell.uses_[shell.uses_[right].twin_].next_ != rails[rail.next_].edge_) {
                return false;
            }
            if (!basis) {
                basis = &net->basis_[1];
                if (basis->Range().x != angle ||
                    !ReadRows(*net, *first, start, rise, epsilon, bounds, rows)) {
                    return false;
                }
                angle = basis->Range().y;
            }
            if (net->basis_[1] != *basis || !Matches(*net, rail.curve_, *first, rows, epsilon)) {
                return false;
            }
        }
        for (auto& rail : rails) {
            const auto right = shell.uses_[rail.edge_].next_;
            rail.edge_       = shell.uses_[shell.uses_[right].next_].twin_;
        }
    }
    for (const auto& rail : rails) {
        if (shell.loops_[shell.uses_[rail.edge_].loop_].face_ != motion.outlet_ ||
            shell.uses_[rail.edge_].next_ != rails[rail.next_].edge_) {
            return false;
        }
    }

    /*
     * Sections in distinct sectors can only meet after one full turn.
     * Reserve the maximum angular discrepancy on either side before
     * comparing axial displacement with the entire profile height.
     */
    const auto turn = 2. * std::numbers::pi;
    return angle == total && bounds.radius_ > epsilon &&
           ((turn - angle) * bounds.radius_ > 8. * epsilon ||
            std::abs(rise) * (turn - 2. * bounds.error_) >
                bounds.high_ - bounds.low_ + 8. * epsilon);
}

}
