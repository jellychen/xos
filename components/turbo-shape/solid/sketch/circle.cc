/**
 * @file circle.cc
 * @brief Recognizes complete arc loops and measures planar chord geometry.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "circle.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
using UV = glm::dvec2;

/**
 * @brief One signed revolution in radians.
 */
constexpr double kTurn = 2. * std::numbers::pi;

/**
 * @brief Enlarges a nonnegative uncertainty by one representable step.
 * @param v Error estimate.
 * @return Next higher representable value.
 */
double Up(double v) noexcept {
    return std::nextafter(v, std::numeric_limits<double>::infinity());
}

/**
 * @brief Estimates input uncertainty from binary64 spacing.
 * @param v Stored angle.
 * @return Half of the wider adjacent spacing, rounded away from zero.
 */
double Radius(double v) noexcept {
    v = std::abs(v);
    return std::max(.5 * (Up(v) - v), std::numeric_limits<double>::denorm_min());
}

/**
 * @brief A stored angle and an outward estimate of its uncertainty in radians.
 */
struct Angle {
    /**
     * @brief Nominal angle and absolute radius.
     */
    double value_, error_;

    /**
     * @brief Adds or subtracts a second angular measurement.
     * @param other Signed increment with its own uncertainty.
     * @return Result with accumulated roundoff.
     */
    Angle Add(Angle other) const noexcept {
        const double sum = value_ + other.value_;
        return {sum, Up(Up(error_ + other.error_) + Radius(sum))};
    }

    /**
     * @brief Tests coincidence without allowing uncertainty to hide a whole segment.
     * @param width Absolute angular span.
     * @return True if zero is enclosed with a resolvable error.
     */
    bool Closes(double width) const noexcept {
        return std::abs(value_) <= error_ && error_ < .5 * width;
    }
};
}

/**
 * @brief Expresses a point in units of a positive horizontal chord.
 * @param point Planar point.
 * @param leading Leading X coordinate.
 * @param trailing Trailing X coordinate.
 * @return Normalized point or no result for an invalid chord.
 */
std::optional<glm::dvec2>
ChordCoordinates(glm::dvec2 point, double leading, double trailing) noexcept {
    const double length = trailing - leading;
    if (!(length > 0. && std::isfinite(length))) {
        return {};
    }
    const auto result = UV(point.x - leading, point.y) / length;
    if (!std::isfinite(result.x) || !std::isfinite(result.y)) {
        return {};
    }
    return result;
}

/**
 * @brief Measures a positive turn between two radial directions.
 * @param center Common origin.
 * @param start First ray point.
 * @param end Second ray point.
 * @return Counterclockwise angle modulo one revolution or no result for a missing ray.
 */
std::optional<double>
CounterclockwiseSweep(glm::dvec2 center, glm::dvec2 start, glm::dvec2 end) noexcept {
    const auto a = start - center, b = end - center;
    for (auto v : {a, b}) {
        if (v == UV{} || !std::isfinite(v.x) || !std::isfinite(v.y)) {
            return {};
        }
    }
    const double angle = std::fmod(std::atan2(b.y, b.x) - std::atan2(a.y, a.x), kTurn);
    return angle < 0. ? angle + kTurn : angle;
}

/**
 * @brief Compares the stored supports of two circles.
 * @param a First circle.
 * @param b Second circle.
 * @param tolerance Strict center and radius tolerance.
 * @return True if both errors fall below the tolerance.
 */
bool SameCircle(const SketchCircle& a, const SketchCircle& b, double tolerance) noexcept {
    return std::abs(a.radius_ - b.radius_) < tolerance &&
           glm::distance(a.center_, b.center_) < tolerance;
}

/**
 * @brief Places a note beside the rightmost point of a circle.
 * @param circle Supporting circle.
 * @param height Note height in model units.
 * @return Lower corner of the note.
 */
glm::dvec2 NoteBeside(const SketchCircle& circle, double height) noexcept {
    return {circle.center_.x + circle.radius_ + .5 * height, circle.center_.y - .5 * height};
}

/**
 * @brief Recognizes one directed turn of contiguous arcs on exactly one stored circle.
 * @param loop Borrowed cyclic segment list.
 * @return Circle or no result for gaps, mixed supports or unresolved closure.
 */
std::optional<SketchCircle> LoopCircle(std::span<const SketchSegment> loop) noexcept {
    if (loop.empty() || loop.size() > 200000) {
        return {};
    }
    const auto* first = std::get_if<CircularArc>(&loop.front());
    if (!first || !(first->radius_ > 0. && std::isfinite(first->radius_) &&
                    std::isfinite(first->center_.x) && std::isfinite(first->center_.y))) {
        return {};
    }

    /*
     * Start at the smallest stored angle. This fixes the order in which
     * roundoff is accumulated when the caller rotates the list.
     */
    std::size_t anchor = 0;
    double      base   = first->start_;
    for (std::size_t i = 0; i < loop.size(); ++i) {
        const auto* arc = std::get_if<CircularArc>(&loop[i]);
        if (!arc || arc->center_ != first->center_ || arc->radius_ != first->radius_ ||
            !std::isfinite(arc->start_) || !(std::abs(arc->sweep_) <= kTurn) ||
            std::signbit(arc->sweep_) != std::signbit(first->sweep_) ||
            arc->start_ + arc->sweep_ == arc->start_) {
            return {};
        }
        if (arc->start_ < base) {
            anchor = i;
            base   = arc->start_;
        }
    }

    Angle total{};
    for (std::size_t j = 0; j < loop.size(); ++j) {
        const auto&  arc    = std::get<CircularArc>(loop[(anchor + j) % loop.size()]);
        const auto   start  = j ? Angle{arc.start_, Radius(arc.start_)}.Add({-base, 0.}) : Angle{};
        const auto   gap    = start.Add({-total.value_, total.error_});
        const double cycles = std::round(gap.value_ / kTurn);
        if (!std::isfinite(cycles) || cycles + 1. == cycles || cycles - 1. == cycles) {
            return {};
        }
        const double whole = cycles * kTurn;
        const double error = Up(Up(std::abs(cycles) * Radius(kTurn)) + Radius(whole));
        if (!gap.Add({-whole, error}).Closes(std::abs(arc.sweep_))) {
            return {};
        }
        total = total.Add({arc.sweep_, Radius(arc.sweep_)});
    }
    if (!total.Add({-std::copysign(kTurn, first->sweep_), Radius(kTurn)}).Closes(kTurn)) {
        return {};
    }
    return SketchCircle{first->center_, first->radius_};
}

}
