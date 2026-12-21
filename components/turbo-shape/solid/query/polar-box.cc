/**
 * @file polar-box.cc
 * @brief Evaluates the nonanalytic tensor branch of the SMLib polar box.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "polar-box.h"

#include "vector-angle.h"

#include "solid/surface/tensor-evaluator.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

namespace {
using Point               = glm::dvec3;
using UV                  = glm::dvec2;
constexpr double kZero    = 1.e-12;
constexpr double kSquared = 1.e-24;

/**
 * @brief Unitizes a direction using the squared length threshold.
 * @param v Nonzero vector.
 * @return Normalized direction.
 */
Point Unit(Point v) noexcept {
    const double square = glm::dot(v, v);
    return std::abs(square - 1.) > kSquared ? v / std::sqrt(square) : v;
}

/**
 * @brief Measures one signed polar coordinate after projection.
 * @param pole Central direction.
 * @param axis Rotation axis.
 * @param v Vector to measure.
 * @return Angle in radians.
 */
double Coordinate(Point pole, Point axis, Point v) noexcept {
    auto projected = glm::cross(glm::cross(axis, v), axis);
    if (glm::dot(projected, projected) < kSquared) {
        return 0.;
    }
    projected          = Unit(projected);
    const double d     = glm::dot(projected, pole);
    const double angle = d > 1. - kZero ? 0. : d < -1. + kZero ? std::numbers::pi : std::acos(d);
    return glm::dot(glm::cross(pole, projected), axis) < 0. ? -angle : angle;
}

}

/**
 * @brief Accumulates one normal and promotes a point to an arc or a region.
 * @param normal Control polygon normal or a sampled unit normal.
 * @param reference Parent orientation for the trial box.
 */
void PolarBox::Add(Point normal, const Point* reference) noexcept {
    if (state_ == State::UNBOUNDED || glm::dot(normal, normal) < kSquared) {
        return;
    }
    if (state_ == State::EMPTY) {
        if (reference) {
            const auto axis = glm::cross(glm::cross(*reference, normal), *reference);
            if (glm::dot(axis, axis) > kSquared) {
                x_     = Unit(axis);
                z_     = *reference;
                y_     = glm::cross(z_, x_);
                state_ = State::PROJECTED;
                Add(normal, nullptr);
                return;
            }
        }
        x_ = Unit(normal);
        z_ = glm::cross(x_, Point(0., 1., 0.));
        if (glm::dot(z_, z_) < kSquared) {
            z_ = glm::cross(x_, Point(0., 0., 1.));
        }
        z_     = Unit(z_);
        y_     = Unit(glm::cross(z_, x_));
        state_ = State::POINT;
        return;
    }
    const auto dot    = glm::dot(x_, normal);
    const bool region = state_ == State::REGION;
    if (state_ == State::POINT || state_ == State::PROJECTED) {
        const auto cross = glm::cross(normal, x_);
        if (glm::length(cross) < kZero) {
            if (dot < kZero) {
                state_ = State::UNBOUNDED;
            }
            return;
        }
        if (state_ == State::POINT) {
            y_ = Unit(cross);
            z_ = Unit(glm::cross(x_, y_));
        }
        state_ = State::ARC;
    }
    const auto size = glm::abs(normal);
    if (dot < (region ? kZero * (1. + std::max({size.x, size.y, size.z})) : kZero)) {
        state_ = State::UNBOUNDED;
        return;
    }
    const UV uv(Coordinate(x_, y_, normal), Coordinate(x_, z_, normal));
    low_  = glm::min(low_, uv);
    high_ = glm::max(high_, uv);
    if (region && std::abs(high_.x - low_.x) < 1.e-6) {
        const auto old = -y_;
        y_             = z_;
        z_             = old;
        state_         = State::ARC;
    } else if (std::abs(uv.y) > 1.e-6) {
        state_ = State::REGION;
    }
}

/**
 * @brief Computes spherical excess using the four great circle boundaries.
 * @return Area on the unit sphere.
 */
double PolarBox::Area() const noexcept {
    if (state_ != State::REGION) {
        return state_ == State::UNBOUNDED ? 4. * std::numbers::pi : 0.;
    }
    const auto a = -std::sin(low_.x) * x_ - std::cos(low_.x) * z_;
    const auto b = -std::sin(high_.x) * x_ - std::cos(high_.x) * z_;
    const auto c = -std::sin(low_.y) * x_ + std::cos(low_.y) * y_;
    const auto d = -std::sin(high_.y) * x_ + std::cos(high_.y) * y_;
    return 2. * std::numbers::pi - VectorAngle(a, c) - VectorAngle(a, -d) - VectorAngle(b, d) -
           VectorAngle(b, -c);
}

/**
 * @brief Maps polar angles to one normal on the angular envelope.
 * @param angles Boundary angles.
 * @return Direction or zero at an unbounded pole.
 */
Point PolarBox::Vector(UV angles) const noexcept {
    const double a = std::cos(angles.x), b = std::cos(angles.y);
    const Point  v = a * x_ - std::sin(angles.x) * z_;
    if (state_ == State::ARC) {
        return v;
    }
    if (a <= kZero || b <= kZero) {
        return Point(0.);
    }
    return Unit(v + std::sin(angles.y) * a / b * y_);
}

/**
 * @brief Tests boundary vectors for a sign change or a near perpendicular direction.
 * @param direction Normalized line direction.
 * @return True if the box cannot rule out tangency.
 */
bool PolarBox::HasPerpendicular(Point direction) const noexcept {
    if (state_ == State::EMPTY || state_ == State::UNBOUNDED) {
        return true;
    }
    const auto       unit       = Unit(direction);
    constexpr double kTolerance = 1.e-6 * 100.;
    if (state_ == State::POINT || state_ == State::PROJECTED) {
        return std::abs(glm::dot(x_, unit)) < kTolerance;
    }
    bool positive = false, negative = false;
    for (auto uv : {low_, UV(high_.x, low_.y), high_, UV(low_.x, high_.y)}) {
        const auto n = Vector(uv);
        if (std::abs(glm::dot(n, unit)) < kTolerance) {
            return true;
        }
        const double dot = glm::dot(n, direction);
        positive |= dot > kTolerance;
        negative |= dot < -kTolerance;
    }
    return positive && negative;
}

/**
 * @brief Expands trial frames with center, side and control polygon normals.
 * @param net Local tensor.
 * @param points U-fast Cartesian control grid.
 * @param parent Previous angular frame.
 * @return Box with smaller polar area.
 */
PolarBox
PolarBox::Build(const Tensor& net, std::span<const Point> points, const PolarBox* parent) noexcept {
    PolarBox local, trial;
    const auto& [u, v] = net.basis_;
    const auto width = u.Count(), height = v.Count();
    if (points.size() != width * height) {
        return {};
    }
    const Point* reference = nullptr;
    if (parent && parent->state_ != State::EMPTY) {
        const auto extent = parent->high_ - parent->low_;
        reference         = extent.x > extent.y ? &parent->z_ : &parent->y_;
    }
    const auto add = [&](Point n) {
        local.Add(n, nullptr);
        if (reference) {
            trial.Add(n, reference);
        }
    };
    TensorEvaluator evaluator(net);
    const UV        lo(u.Range().x, v.Range().x), hi(u.Range().y, v.Range().y);
    for (auto f : {UV(.5, .5), UV(1., .5), UV(.5, 1.)}) {
        const auto uv = lo + f * (hi - lo);
        const auto j  = evaluator.Evaluate(uv.x, uv.y, false);
        if (!j) {
            return {};
        }
        const auto n = glm::cross(j->du_, j->dv_);
        if (glm::dot(n, n) < kSquared) {
            return {};
        }
        add(Unit(n));
    }
    for (std::size_t i = 0; i < width; ++i) {
        for (std::size_t j = 0; j < height; ++j) {
            const auto k     = j * width + i;
            const auto along = [&](Point du) {
                if (j > 1) {
                    add(glm::cross(du, points[k] - points[k - width]));
                }
                if (j + 1 < height) {
                    add(glm::cross(du, points[k + width] - points[k]));
                }
            };
            if (i > 1) {
                along(points[k] - points[k - 1]);
            }
            if (i + 1 < width) {
                along(points[k + 1] - points[k]);
            }
        }
    }
    return reference && trial.Area() < local.Area() - kZero ? trial : local;
}
}
