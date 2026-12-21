/**
 * @file arc.cc
 * @brief Constructs sketch circles and classifies oriented line and arc pieces.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "arc.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
using UV = glm::dvec2;

/**
 * @brief Shortest resolved chord and angular exclusion at a complete turn.
 */
constexpr double kChord = 1.e-9;

/**
 * @brief One revolution in radians.
 */
constexpr double kTurn = 2. * std::numbers::pi;

/**
 * @brief Rejects nonfinite sketch coordinates.
 * @param v Coordinate pair.
 * @return True for finite values.
 */
bool Finite(UV v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y);
}

/**
 * @brief Computes oriented twice area.
 * @param a First displacement.
 * @param b Second displacement.
 * @return Signed determinant.
 */
double Cross(UV a, UV b) noexcept {
    /*
     * Recover the residual of the rounded second product. With a single
     * fused subtraction even two identical vectors can appear nonparallel.
     */
    const double rounded = a.y * b.x;
    return std::fma(a.x, b.y, -rounded) + std::fma(-a.y, b.x, rounded);
}

/**
 * @brief Drops coordinates that overflow during construction.
 * @param p Constructed point.
 * @return Finite point or no result.
 */
std::optional<UV> Checked(UV p) noexcept {
    if (!Finite(p)) {
        return {};
    }
    return p;
}

}

/**
 * @brief Measures the length of a sketch chord.
 * @param a First point.
 * @param b Second point.
 * @return Euclidean length in sketch units.
 */
double SketchDistance(glm::dvec2 a, glm::dvec2 b) noexcept {
    const auto v = b - a;

    /*
     * Include both squared-length residuals before adding the dominant term.
     * A single rounding step can otherwise select the opposite arc on ties.
     */
    const double x = std::max(std::abs(v.x), std::abs(v.y));
    const double y = std::min(std::abs(v.x), std::abs(v.y));
    if (!Finite(v) || x > 0x1p510 || y < 0x1p-450) {
        return std::hypot(v.x, v.y);
    }
    const double xx = x * x, yy = y * y;
    const double error = std::fma(x, x, -xx) + std::fma(y, y, -yy);
    return std::sqrt((error + yy) + xx);
}

/**
 * @brief Normalizes a sketch chord.
 * @param from Chord start.
 * @param to Chord end.
 * @return Unit direction or no value for nonfinite length or length at most 1e-9.
 */
std::optional<glm::dvec2> UnitBetween(glm::dvec2 from, glm::dvec2 to) noexcept {
    const double length = SketchDistance(from, to);
    if (!(length > kChord && std::isfinite(length))) {
        return {};
    }
    return (to - from) / length;
}

/**
 * @brief Turns a unit chord counterclockwise by a quarter turn.
 * @param from Chord start.
 * @param to Chord end.
 * @return Left normal or no value for an invalid chord.
 */
std::optional<glm::dvec2> LeftNormalBetween(glm::dvec2 from, glm::dvec2 to) noexcept {
    const auto d = UnitBetween(from, to);
    if (!d) {
        return {};
    }
    return UV(-d->y, d->x);
}

/**
 * @brief Constructs a circle through two points with a prescribed first tangent.
 * @param from Contact point.
 * @param other Second point.
 * @param direction Unit tangent at the first point.
 * @return Center and positive radius or no value for a singular construction.
 */
std::optional<SketchCircle>
TangentArcCenter(glm::dvec2 from, glm::dvec2 other, glm::dvec2 direction) noexcept {
    const UV     chord = other - from, normal(-direction.y, direction.x);
    const double span = SketchDistance(from, other), height = glm::dot(normal, chord);
    if (!(span > kChord && std::abs(height) > kChord * span &&
          std::abs(glm::dot(direction, direction) - 1.) <= 1.e-9)) {
        return {};
    }
    const double offset = glm::dot(chord, chord) / (2. * height);
    const auto   center = from + normal * offset;
    if (!Finite(center) || !std::isfinite(offset)) {
        return {};
    }
    return SketchCircle{center, std::abs(offset)};
}

/**
 * @brief Projects a pick onto the perpendicular bisector.
 * @param start Chord start.
 * @param end Chord end.
 * @param pick Cursor position.
 * @return Closest center on the bisector or no value for invalid geometry.
 */
std::optional<glm::dvec2>
BisectorCenter(glm::dvec2 start, glm::dvec2 end, glm::dvec2 pick) noexcept {
    const auto n = LeftNormalBetween(start, end);
    if (!n) {
        return {};
    }
    const UV mid = .5 * start + .5 * end;
    return Checked(mid + *n * glm::dot(pick - mid, *n));
}

/**
 * @brief Checks tangency to a circle at the pick.
 * @param center Circle center.
 * @param point Radial endpoint.
 * @param direction Unit tangent to test.
 * @return True if the radial dot product is within one millionth.
 */
bool IsSquareToRadius(glm::dvec2 center, glm::dvec2 point, glm::dvec2 direction) noexcept {
    const auto radial = UnitBetween(center, point);
    return radial && std::abs(glm::dot(direction, direction) - 1.) <= 1.e-9 &&
           std::abs(glm::dot(*radial, direction)) <= 1.e-6;
}

/**
 * @brief Tests incidence with an infinite sketch line.
 * @param point Query point.
 * @param origin Line origin.
 * @param direction Nonzero direction.
 * @param tolerance Maximum perpendicular distance.
 * @return True for a valid line containing the point within tolerance.
 */
bool OnLine(glm::dvec2 point, glm::dvec2 origin, glm::dvec2 direction, double tolerance) noexcept {
    const auto unit = UnitBetween({}, direction);
    return unit && std::isfinite(tolerance) && std::abs(Cross(*unit, point - origin)) <= tolerance;
}

/**
 * @brief Solves the two chord bisectors in translated coordinates.
 * @param a First point.
 * @param b Second point.
 * @param c Third point.
 * @return Finite center or no value when the determinant is too small.
 */
std::optional<glm::dvec2> Circumcenter(glm::dvec2 a, glm::dvec2 b, glm::dvec2 c) noexcept {
    const UV     u = b - a, v = c - a;
    const double d = 2. * Cross(u, v);
    if (!(std::isfinite(d) && std::abs(d) >= 1.e-12)) {
        return {};
    }
    const auto w = glm::dot(u, u) * v - glm::dot(v, v) * u;
    return Checked(a + UV(w.y, -w.x) / d);
}

/**
 * @brief Finds a circle shared by short sketch chords.
 * @param lines Borrowed endpoints of at least three chords.
 * @param tolerance Relative radial allowance scaled by one plus the sampled span.
 * @return Circle or no value for inconsistent or overly long chords.
 */
std::optional<SketchCircle> LinesOnCircle(
    std::span<const PlanarLine> lines,
    double                      tolerance) noexcept {
    if (lines.size() < 3 || !(tolerance >= 0. && std::isfinite(tolerance))) {
        return {};
    }

    /*
     * Select three well separated vertices. Reuse the best distance and skip
     * shared endpoints in a chain. Equal distances favor the last occurrence.
     */
    const UV a = lines.front().front();
    if (!Finite(a)) {
        return {};
    }
    UV     b = a, c = a, last = a;
    double far = 0., spread = 0.;
    for (const auto& line : lines) {
        for (auto p : line) {
            if (p == last) {
                continue;
            }
            if (!Finite(p)) {
                return {};
            }
            last                 = p;
            const UV     delta   = p - a;
            const double squared = glm::dot(delta, delta);
            if (!std::isfinite(squared)) {
                return {};
            }
            if (squared >= far) {
                b   = p;
                far = squared;
            }
        }
    }
    last = a;
    for (const auto& line : lines) {
        for (auto p : line) {
            if (p == last) {
                continue;
            }
            last           = p;
            const UV     u = p - a, v = p - b;
            const double d = std::min(glm::dot(u, u), glm::dot(v, v));
            if (d >= spread) {
                c      = p;
                spread = d;
            }
        }
    }

    const auto center = Circumcenter(a, b, c);
    if (!center) {
        return {};
    }
    const double radius    = SketchDistance(*center, a),
                 allowance = tolerance * (1. + SketchDistance(a, b));
    if (!std::isfinite(radius) || !std::isfinite(allowance)) {
        return {};
    }

    /*
     * Compare squared distances away from the threshold. Use the original
     * length predicate within its rounding band, including exact hexagons.
     */
    const double cutoff   = radius * radius * (1. - 8. * std::numeric_limits<double>::epsilon());
    UV           previous = a;
    for (const auto& line : lines) {
        const auto chord = line[0] - line[1];
        if (glm::dot(chord, chord) >= cutoff && SketchDistance(line[0], line[1]) > radius) {
            return {};
        }
        for (auto p : line) {
            if (p != previous && std::abs(SketchDistance(p, *center) - radius) > allowance) {
                return {};
            }
            previous = p;
        }
    }
    return SketchCircle{*center, radius};
}

/**
 * @brief Reconstructs the oriented circular arc passing through a third pick.
 * @param start First endpoint.
 * @param end Last endpoint.
 * @param through Interior arc point.
 * @return Directed arc with the requested endpoints or no value on degeneracy.
 */
std::optional<CircularArc>
ThreePointCircle(glm::dvec2 start, glm::dvec2 end, glm::dvec2 through) noexcept {
    const auto center = Circumcenter(start, through, end);
    const auto normal = LeftNormalBetween(start, end);
    if (!center || !normal) {
        return {};
    }
    const double radius = SketchDistance(start, *center);
    if (!(radius > kChord && std::isfinite(radius))) {
        return {};
    }
    const auto   mid   = .5 * start + .5 * end;
    const double minor = 2. * std::asin(std::min(1., SketchDistance(start, end) / (2. * radius)));
    const bool   major = glm::dot(*normal, through - mid) * glm::dot(*normal, *center - mid) > 0.;
    const double turn =
        std::copysign(major ? kTurn - minor : minor, Cross(through - start, end - start));
    return CircularArc{*center, radius, std::atan2(start.y - center->y, start.x - center->x), turn};
}

/**
 * @brief Picks the admissible arc midpoint nearest the cursor.
 * @param start First endpoint.
 * @param end Last endpoint.
 * @param pick Cursor in sketch space.
 * @param radius Optional fixed radius.
 * @param sweep Optional unsigned angle in radians, taking precedence.
 * @return Midpoint or no value for incompatible constraints.
 */
std::optional<glm::dvec2> ArcThirdPoint(
    glm::dvec2            start,
    glm::dvec2            end,
    glm::dvec2            pick,
    std::optional<double> radius,
    std::optional<double> sweep) noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    const auto n = LeftNormalBetween(start, end);
    if (!n || !Finite(pick)) {
        return {};
    }
    const double half = .5 * SketchDistance(start, end);
    const UV     mid  = .5 * start + .5 * end;
    if (sweep) {
        if (!(*sweep > kChord && *sweep < kTurn - kChord)) {
            return {};
        }
        const double side = glm::dot(pick - mid, *n) < 0. ? -1. : 1.;
        return Checked(mid + *n * (side * half * std::tan(.25 * *sweep)));
    }
    if (!radius || !std::isfinite(*radius) || *radius < half - .5 * kChord) {
        return {};
    }

    /*
     * Rationalize the small sagitta to avoid subtracting nearly equal radii.
     * Preserve the selection order when the cursor is exactly on a bisector.
     */
    const double r      = *radius;
    const double height = r < 0x1p510
                              ? std::sqrt(std::max(0., r * r - half * half))
                              : r * std::sqrt(std::max(0., (1. - half / r) * (1. + half / r)));
    const double small  = half < r * 1.e-3 ? half * ((half / r) / (1. + height / r)) : r - height;
    const double large  = r + height;
    double       best   = std::numeric_limits<double>::infinity();
    std::optional<UV> result;
    for (double offset : {large, -small, small, -large}) {
        const auto   p = mid + *n * offset;
        const double d = SketchDistance(p, pick);
        if (d < best) {
            best   = d;
            result = p;
        }
    }
    return result;
}

/**
 * @brief Classifies the left of a loop edge against a directed line.
 * @param edge Oriented loop edge.
 * @param line Two points on the supporting line.
 * @param tolerance Nonnegative relative tolerance.
 * @return True for matching sense, false for opposite sense, empty if unrelated.
 */
std::optional<bool>
LeftSideAlongLine(const PlanarLine& edge, const PlanarLine& line, double tolerance) noexcept {
    const auto   v      = line.back() - line.front();
    const double length = SketchDistance(line.front(), line.back()),
                 scale  = 1. + length + SketchDistance({}, line.front());
    if (!(tolerance >= 0. && std::isfinite(scale) && length > tolerance * (1. + length))) {
        return {};
    }
    const double limit = tolerance * scale * length;
    for (auto p : edge) {
        if (!(std::abs(Cross(p - line.front(), v)) <= limit)) {
            return {};
        }
    }
    const double dot = glm::dot(edge.back() - edge.front(), v);
    if (!std::isfinite(dot) || dot == 0.) {
        return {};
    }
    return dot > 0.;
}

/**
 * @brief Classifies an oriented arc on a supporting circle.
 * @param arc Boundary arc with signed turn.
 * @param circle Supporting circle.
 * @param tolerance Nonnegative relative tolerance.
 * @return True for the interior, false for the exterior, empty if unrelated.
 */
std::optional<bool> LeftSideInsideCircle(
    const CircularArc&  arc,
    const SketchCircle& circle,
    double              tolerance) noexcept {
    const double radius    = std::abs(circle.radius_);
    const double allowance = tolerance * (1. + radius + SketchDistance({}, circle.center_));
    if (!(std::isfinite(allowance) && std::isfinite(arc.sweep_) && arc.sweep_ != 0. &&
          SketchDistance(arc.center_, circle.center_) <= allowance &&
          std::abs(std::abs(arc.radius_) - radius) <= allowance)) {
        return {};
    }
    return arc.sweep_ > 0.;
}

/**
 * @brief Selects the middle of the shorter arc between reflected crossings.
 * @param circle Supporting circle.
 * @param toward Point on the reflection axis.
 * @param crossing One crossing on the circle.
 * @return Midpoint or no value for an undefined axis.
 */
std::optional<glm::dvec2>
ShorterPieceMiddle(const SketchCircle& circle, glm::dvec2 toward, glm::dvec2 crossing) noexcept {
    const auto unit = UnitBetween(circle.center_, toward);
    if (!unit || !Finite(crossing)) {
        return {};
    }
    const double side = glm::dot(crossing - circle.center_, *unit) >= 0. ? 1. : -1.;
    return Checked(circle.center_ + *unit * (circle.radius_ * side));
}

/**
 * @brief Measures the unsigned turn between two sketch tangents.
 * @param before Incoming direction.
 * @param after Outgoing direction.
 * @return Angle in radians or no value for nonfinite or vanishing directions.
 */
std::optional<double> JointTurn(glm::dvec2 before, glm::dvec2 after) noexcept {
    const double aa = glm::dot(before, before), bb = glm::dot(after, after);
    if (!(aa > 1.e-24 && bb > 1.e-24 && Finite(before) && Finite(after))) {
        return {};
    }
    if (!std::isfinite(aa * bb)) {
        before /= std::max(std::abs(before.x), std::abs(before.y));
        after /= std::max(std::abs(after.x), std::abs(after.y));
    }
    return std::atan2(std::abs(Cross(before, after)), glm::dot(before, after));
}

}
