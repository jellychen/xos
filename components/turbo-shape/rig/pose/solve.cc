/**
 * @file solve.cc
 * @brief Solves positional goals analytically for limbs and by FABRIK for longer chains.
 */

#include "solve.h"

#include "rig/animation/sampling.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace XOS::TS::Rig::Detail {

namespace {

using Point = glm::dvec3;

/**
 * @brief Returns a normalized displacement with a deterministic coincident-point fallback.
 * @param value Direction to normalize.
 * @param fallback Unit direction available at a singularity.
 * @return Unit direction.
 */
Point Unit(const Point& value, const Point& fallback) {
    const double length = glm::length(value);
    return length > 0 ? value / length : fallback;
}

/**
 * @brief Chooses the bend plane from a pole, then the original pose, then the local frame.
 * @param points Current joint positions in parent order.
 * @param axis Unit vector from anchor to goal.
 * @param pole Optional mesh-space pole point.
 * @param reference Preferred fallback direction from the root frame.
 * @param epsilon Geometric tolerance for collinearity.
 * @return Deterministic unit vector perpendicular to the target axis.
 */
Point Bend(
    std::span<const Point>      points,
    const Point&                axis,
    const std::optional<Point>& pole,
    const Point&                reference,
    double                      epsilon) {
    const auto perpendicular = [&](const Point& v) {
        return glm::cross(axis, glm::cross(v, axis));
    };
    if (pole) {
        const auto side = perpendicular(*pole - points.front());
        if (glm::length(side) > epsilon) {
            return glm::normalize(side);
        }
    }
    for (size_t i = 1; i + 1 < points.size(); ++i) {
        const auto side = perpendicular(points[i] - points.front());
        if (glm::length(side) > epsilon) {
            return glm::normalize(side);
        }
    }
    const auto local = perpendicular(reference);
    if (glm::length(local) > 1e-10) {
        return glm::normalize(local);
    }
    const Point alternate = std::abs(axis.x) < 0.75 ? Point(1, 0, 0) : Point(0, 0, 1);
    return glm::normalize(perpendicular(alternate));
}

/**
 * @brief Aligns a solved chain to its pole by rotating around the anchored endpoint axis.
 * @param points Positions from the root through the end effector.
 * @param side Desired radial direction.
 * @param epsilon Threshold for an undefined bend plane.
 */
void AlignPole(std::span<Point> points, const Point& side, double epsilon) {
    const auto origin = points.front();
    const auto delta  = points.back() - origin;
    if (glm::length(delta) <= epsilon) {
        return;
    }
    const auto axis = glm::normalize(delta);
    for (size_t i = 1; i + 1 < points.size(); ++i) {
        const auto offset = points[i] - origin;
        const auto radial = offset - axis * glm::dot(axis, offset);
        if (glm::length(radial) <= epsilon) {
            continue;
        }
        const double angle =
            std::atan2(glm::dot(axis, glm::cross(radial, side)), glm::dot(radial, side));
        const glm::dmat3 turn(glm::rotate(glm::dmat4(1), angle, axis));
        for (auto& p : points.subspan(1, points.size() - 2)) {
            p = origin + turn * (p - origin);
        }
        break;
    }
}

/**
 * @brief Finishes a stalled iterative solve by intersecting consecutive reach intervals.
 * @param joints Approximate solution with an anchored root.
 * @param lengths Length of each rigid segment.
 * @param goal Reachable endpoint, after any requested clamping.
 * @param side Reference direction at a singular projection.
 * @param epsilon Distance at which two sphere centers coincide.
 */
void Complete(
    std::span<Point>        joints,
    std::span<const double> lengths,
    const Point&            goal,
    const Point&            side,
    double                  epsilon) {
    /*
     * A freely rotating suffix reaches a spherical shell. Its inner radius
     * is the unmatched portion of its longest bone. Cache both radii in
     * reverse order so the forward pass needs constant time per joint.
     */
    std::vector<std::pair<double, double>> reach(lengths.size());
    double                                 total = 0, longest = 0;
    for (size_t i = lengths.size(); i-- > 0;) {
        total += lengths[i];
        longest  = std::max(longest, lengths[i]);
        reach[i] = {std::max(0.0, 2 * longest - total), total};
    }
    for (size_t i = 0; i + 1 < lengths.size(); ++i) {
        const auto   start        = joints[i];
        const auto   preferred    = Unit(joints[i + 1] - start, side);
        const double radius       = glm::distance(start, goal);
        const double segment      = lengths[i];
        const auto   candidate    = start + segment * preferred;
        const double distance     = glm::distance(candidate, goal);
        const auto [inner, outer] = reach[i + 1];
        if (radius <= epsilon || (distance >= inner && distance <= outer)) {
            joints[i + 1] = candidate;
            continue;
        }

        /*
         * Keep the nearest feasible radial distance and the current bend
         * plane. Only the angle to the goal needs to change.
         */
        const double remaining = std::clamp(distance, inner, outer);
        const Point  axis      = (goal - start) / radius;
        const Point  radial    = Bend(joints.subspan(i, 3), axis, std::nullopt, side, epsilon);
        const double along     = std::clamp(
            0.5 * (radius + (segment - remaining) * (segment + remaining) / radius),
            -segment,
            segment);
        const double height = std::sqrt((segment - along) * (segment + along));
        joints[i + 1]       = start + along * axis + height * radial;
    }
    const auto& last = joints[joints.size() - 2];
    joints.back()    = last + lengths.back() * Unit(goal - last, side);
}

/**
 * @brief Alternates tip-to-root and root-to-tip length projections.
 * @param joints Private positions, overwritten at every pass.
 * @param lengths Unstretched segment lengths.
 * @param goal Reachable target.
 * @param side Bend direction for an initially collinear chain.
 * @param options Error and iteration limits.
 * @param epsilon Geometric singularity threshold.
 * @return True if the tip reaches the target within tolerance.
 */
bool Iterate(
    std::span<Point>        joints,
    std::span<const double> lengths,
    const Point&            goal,
    const Point&            side,
    const IKConstraint&     options,
    double                  epsilon) {
    const Point anchor = joints.front();
    const auto  axis   = Unit(goal - anchor, Unit(joints[1] - anchor, Point(0, 1, 0)));

    /*
     * Exact collinearity is a stationary configuration of the length projections.
     * Select a bend side before the first pass, never from the previous animation sample.
     */
    bool straight = true;
    for (const auto& p : joints) {
        if (glm::length(glm::cross(p - anchor, axis)) > epsilon) {
            straight = false;
            break;
        }
    }
    if (glm::distance(joints.back(), goal) <= options.tolerance_) {
        return true;
    }
    if (straight) {
        for (size_t i = 1; i < lengths.size(); ++i) {
            const double t = double(i) / lengths.size();
            joints[i] += (4 * t * (1 - t) * lengths[i - 1]) * side;
        }
    }
    for (uint32_t pass = 0; pass < options.iterations_; ++pass) {
        joints.back() = goal;
        for (size_t i = lengths.size(); i-- > 0;) {
            const auto direction = Unit(joints[i] - joints[i + 1], -axis);
            joints[i]            = joints[i + 1] + lengths[i] * direction;
        }
        joints.front() = anchor;
        for (size_t i = 0; i < lengths.size(); ++i) {
            const auto direction = Unit(joints[i + 1] - joints[i], axis);
            joints[i + 1]        = joints[i] + lengths[i] * direction;
        }
        if (glm::distance(joints.back(), goal) <= options.tolerance_) {
            return true;
        }
    }
    return false;
}

}

/**
 * @brief Validates the included-angle change of a two-bone chain.
 * @param constraint Static options.
 * @param count Number of segments.
 * @return True for an absent range or a bounded ordered interval on a limb.
 */
bool ValidBend(const IKConstraint& constraint, size_t count) noexcept {
    const auto& bend = constraint.bend_;
    return !bend ||
           (count == 2 && bend->x >= 0 && bend->x <= bend->y && bend->y <= std::numbers::pi);
}

/**
 * @brief Checks pole and endpoint coordinates before interpolation or solving.
 * @param target Mesh-space control.
 * @return True for supported timing, unit-interval influence and finite control values.
 */
bool ValidTarget(const IKTarget& target) noexcept {
    const auto finite = [](const Point& p) {
        return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
    };
    return target.influence_ >= 0 && target.influence_ <= 1 &&
           ValidInterpolation(target.interpolation_) && finite(target.position_) &&
           (!target.pole_ || finite(*target.pole_)) && std::isfinite(target.roll_.x) &&
           std::isfinite(target.roll_.y);
}

/**
 * @brief Preserves lengths and the first joint while moving the terminal joint.
 * @param joints Private FK positions from root head to final tail.
 * @param constraint Sampled control and convergence policy.
 * @param reference Unit transverse axis of the root.
 * @return Final positional error or the reason for rejecting a chain.
 */
Result Solve(std::span<Point> joints, const IKConstraint& constraint, const Point& reference) {
    if (joints.size() < 2 || !ValidBend(constraint, joints.size() - 1) ||
        !ValidTarget(constraint.target_) ||
        !(std::isfinite(constraint.tolerance_) && constraint.tolerance_ > 0) ||
        !constraint.iterations_ || constraint.iterations_ > 10000) {
        return {Status::INVALID};
    }

    const auto&           target    = constraint.target_;
    const Point           anchor    = joints.front();
    const double          requested = glm::distance(target.position_, anchor);
    std::array<double, 2> limb;
    std::vector<double>   storage;
    const size_t          count = joints.size() - 1;
    if (count > limb.size()) {
        storage.resize(count);
    }
    const std::span<double> lengths(count > limb.size() ? storage.data() : limb.data(), count);
    double                  total = 0;
    for (size_t i = 0; i < lengths.size(); ++i) {
        lengths[i] = glm::distance(joints[i], joints[i + 1]);
        if (!(lengths[i] > 0)) {
            return {Status::INVALID};
        }
        total += lengths[i];
    }
    if (!std::isfinite(total) || !std::isfinite(requested)) {
        return {Status::INVALID};
    }
    const auto   longest = std::max_element(lengths.begin(), lengths.end());
    const double inner   = std::max(0.0, *longest - (total - *longest));
    double       minimum = inner, maximum = total;
    if (constraint.bend_) {
        /*
         * The law of cosines is monotone across the bend interval. The half-angle
         * form retains the small radius of a nearly folded equal-length limb.
         */
        const auto reach = [&](double angle) {
            if (angle == 0) {
                return total;
            }
            if (angle == std::numbers::pi) {
                return inner;
            }
            const double cross =
                2 * std::sqrt(lengths[0]) * std::sqrt(lengths[1]) * std::cos(angle * 0.5);
            return std::clamp(std::hypot(inner, cross), inner, total);
        };
        minimum = reach(constraint.bend_->y);
        maximum = reach(constraint.bend_->x);
    }
    /*
     * Avoid a spurious square-root elbow deflection when FK and the sum
     * of its segment lengths round in opposite directions at full extension.
     */
    const double slack =
        std::min(4 * std::numeric_limits<double>::epsilon() * total, constraint.tolerance_);
    const double radius = requested >= maximum - slack   ? maximum
                          : requested <= minimum + slack ? minimum
                                                         : requested;
    const double excess = std::abs(requested - radius);
    if (!constraint.clamp_ && excess > constraint.tolerance_) {
        return {Status::UNREACHABLE, UINT32_MAX, excess};
    }

    const Point axis = Unit(
        target.position_ - anchor,
        Unit(joints.back() - anchor, glm::normalize(joints[1] - anchor)));
    const Point  goal    = anchor + radius * axis;
    const double epsilon = total * 64 * std::numeric_limits<double>::epsilon();
    if (radius == total || (inner > 0 && radius == inner)) {
        /*
         * At either radial boundary there is a unique collinear layout, up to
         * twist. At the inner boundary all shorter segments turn back.
         */
        for (size_t i = 0; i < lengths.size(); ++i) {
            const double sign = radius == total || &lengths[i] == &*longest ? 1 : -1;
            joints[i + 1]     = joints[i] + sign * lengths[i] * axis;
        }
    } else if (lengths.size() == 2) {
        const auto a = lengths[0], b = lengths[1];
        if (radius <= epsilon) {
            const auto direction = target.pole_ ? *target.pole_ - anchor : joints[1] - anchor;
            joints[1]            = anchor + a * Unit(direction, reference);
        } else {
            const auto   side   = Bend(joints, axis, target.pole_, reference, epsilon);
            const double along  = 0.5 * (radius + (a - b) * (a + b) / radius);
            const double height = std::sqrt(std::max(0.0, (a - along) * (a + along)));
            joints[1]           = anchor + along * axis + height * side;
        }
        joints[2] = goal;
    } else {
        const auto side = Bend(joints, axis, target.pole_, reference, epsilon);
        if (!Iterate(joints, lengths, goal, side, constraint, epsilon)) {
            Complete(joints, lengths, goal, side, epsilon);
        }
        if (target.pole_) {
            AlignPole(joints, side, epsilon);
        }
    }
    const double residual = glm::distance(joints.back(), target.position_);
    if (!std::isfinite(residual) || residual > constraint.tolerance_ + excess) {
        return {Status::NOT_CONVERGED, UINT32_MAX, residual};
    }
    return {Status::OK, UINT32_MAX, residual};
}

}
