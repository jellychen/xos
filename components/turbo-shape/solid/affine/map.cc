/**
 * @file map.cc
 * @brief Constructs and inverts affine placements using GLM column vectors.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "map.h"

#include "axes.h"

#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>
#include <glm/matrix.hpp>

namespace XOS::TS::Solid {

namespace {
using Point  = glm::dvec3;
using Matrix = glm::dmat4;

/**
 * @brief Checks all entries including the homogeneous row.
 * @param map Placement matrix.
 * @return True when every component is finite.
 */
bool FiniteMap(const Matrix& map) noexcept {
    for (int i = 0; i < 4; ++i) {
        if (!Detail::Finite(Point(map[i])) || !std::isfinite(map[i].w)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Bounds relative error after a fixed count of rounded operations.
 * @param count Operation count.
 * @return Roundoff amplification factor.
 */
constexpr double Gamma(unsigned count) noexcept {
    const double u = .5 * std::numeric_limits<double>::epsilon() * count;
    return u / (1. - u);
}

/**
 * @brief Tests the normalized determinant against a relative threshold before inversion.
 * @param map Finite affine placement.
 * @param ratio Minimum relative thickness or zero for the algebraic test.
 * @return Finite inverse or no value when the determinant cannot be certified.
 */
std::optional<Matrix> Invert(const Matrix& map, double ratio) noexcept {
    if (!FiniteMap(map) || map[0].w != 0. || map[1].w != 0. || map[2].w != 0. || map[3].w != 1.) {
        return {};
    }

    /*
     * A shared binary exponent leaves the relative test invariant and keeps
     * both the determinant and cofactors representable for uniform scales.
     */
    const auto magnitude = glm::max(
        glm::abs(Point(map[0])), glm::max(glm::abs(Point(map[1])), glm::abs(Point(map[2]))));
    const double largest = std::max({magnitude.x, magnitude.y, magnitude.z});
    if (largest == 0.) {
        return {};
    }
    const int  power = -std::ilogb(largest);
    const auto scale = [power](Point p) {
        return Point(std::scalbn(p.x, power), std::scalbn(p.y, power), std::scalbn(p.z, power));
    };
    const auto   a = scale(Point(map[0])), b = scale(Point(map[1])), c = scale(Point(map[2]));
    const auto   bc = glm::cross(b, c), ca = glm::cross(c, a), ab = glm::cross(a, b);
    const double det   = a.x * bc.x + b.x * ca.x + c.x * ab.x;
    const auto   terms = [](Point u, Point v) { return std::abs(u.y * v.z) + std::abs(v.y * u.z); };
    const double magnitudeSum =
        std::abs(a.x) * terms(b, c) + std::abs(b.x) * terms(c, a) + std::abs(c.x) * terms(a, b);
    const double x = glm::dot(a, a), y = glm::dot(b, b), z = glm::dot(c, c);
    const double floor  = ratio * std::sqrt((x + y + z) * (x * y + x * z + y * z));
    const double margin = std::abs(det) - floor;
    const double error  = Gamma(5) * magnitudeSum * (1. + Gamma(8)) + Gamma(15) * floor +
                         ratio * 1.e-150 + Gamma(1) * std::abs(margin) +
                         256. * std::numeric_limits<double>::denorm_min();
    if (!(margin > error)) {
        return {};
    }

    /*
     * Restore the binary exponent after division. The translated inverse
     * must send the original origin back to zero, including for reflections.
     */
    const auto inverse =
        glm::transpose(glm::dmat3(scale(bc / det), scale(ca / det), scale(ab / det)));
    Matrix result(inverse);
    result[3] = glm::dvec4(-(inverse * Point(map[3])), 1.);
    if (!FiniteMap(result)) {
        return {};
    }
    return result;
}

/**
 * @brief Applies a map to a point and the linear block to its direction.
 * @param map Placement matrix.
 * @param line Directed line.
 * @return Finite transformed point and vector or no result.
 */
std::optional<DatumLine> Carry(const Matrix& map, const DatumLine& line) noexcept {
    const auto origin    = Point(map * glm::dvec4(line.origin_, 1.));
    const auto direction = glm::dmat3(map) * line.direction_;
    if (!Detail::Finite(origin) || !Detail::Finite(direction)) {
        return {};
    }
    return DatumLine{origin, direction};
}
}

/**
 * @brief Builds a positive uniform scale about a stationary point.
 * @param center Fixed world point.
 * @param factor Positive scale ratio.
 * @return Finite placement or no result for an invalid scale.
 */
std::optional<glm::dmat4> Scaling(glm::dvec3 center, double factor) noexcept {
    if (!(std::isfinite(factor) && factor > 0.)) {
        return {};
    }
    const Point translation = center - factor * center;
    if (!Detail::Finite(translation)) {
        return {};
    }
    Matrix result(factor);
    result[3] = glm::dvec4(translation, 1.);
    return result;
}

/**
 * @brief Inverts an affine placement after testing relative thickness.
 * @param map GLM placement with translation in the last column.
 * @return Inverse or no result for a nonfinite, projective or poorly conditioned map.
 */
std::optional<glm::dmat4> Inverse(const glm::dmat4& map) noexcept {
    return Invert(map, 1.e-9);
}

/**
 * @brief Inverts an affine placement without the relative thickness threshold.
 * @param map GLM placement.
 * @return Finite inverse or no result if nonsingularity cannot be established.
 */
std::optional<glm::dmat4> InverseUnchecked(const glm::dmat4& map) noexcept {
    return Invert(map, 0.);
}

/**
 * @brief Tests for rigid motion including reflections.
 * @param map Placement to inspect.
 * @param axisTolerance Positive axis length and dot product tolerance.
 * @param affineTolerance Positive homogeneous entry tolerance.
 * @return True for a finite rigid placement within the two strict tolerances.
 */
bool IsRigid(const glm::dmat4& map, double axisTolerance, double affineTolerance) noexcept {
    if (!(axisTolerance > 0. && affineTolerance > 0. && std::isfinite(axisTolerance) &&
          std::isfinite(affineTolerance) && FiniteMap(map) &&
          std::abs(map[3].w - 1.) < affineTolerance)) {
        return false;
    }
    for (int i = 0; i < 3; ++i) {
        const auto axis = Point(map[i]);
        if (std::abs(map[i].w) >= affineTolerance ||
            std::abs(glm::length(axis) - 1.) >= axisTolerance ||
            std::abs(glm::dot(axis, Point(map[(i + 1) % 3]))) >= axisTolerance) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Finds the in-plane change from a prior placement to a new placement.
 * @param seen Prior placement.
 * @param now Current placement.
 * @param plane Orthonormal projection frame.
 * @return Linear map and translation or no value for identity, tilt or reversed area.
 */
std::optional<PlaneMotion>
ProjectionMotion(const glm::dmat4& seen, const glm::dmat4& now, const PlaneForm& plane) noexcept {
    const auto inverse = InverseUnchecked(seen);
    if (!inverse) {
        return {};
    }
    const Matrix change = now * *inverse;
    if (!FiniteMap(change) || !Detail::Finite(plane.origin_) || !Detail::Finite(plane.du_) ||
        !Detail::Finite(plane.dv_)) {
        return {};
    }
    bool changed = false;
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            changed |= std::abs(change[i][j] - double(i == j)) >= 1.e-12;
        }
    }
    const glm::dmat3 linear(change);
    const auto       n = glm::cross(plane.du_, plane.dv_);
    if (!changed || glm::length(linear * n - n) > 1.e-9) {
        return {};
    }
    const auto local = [&](Point v) {
        return glm::dvec2(glm::dot(v, plane.du_), glm::dot(v, plane.dv_));
    };
    const glm::dmat2 planar(local(linear * plane.du_), local(linear * plane.dv_));
    const auto       shift = local((linear * plane.origin_ + Point(change[3])) - plane.origin_);
    if (!(std::abs(glm::determinant(planar) - 1.) < 1.e-9 && std::isfinite(shift.x) &&
          std::isfinite(shift.y))) {
        return {};
    }
    return PlaneMotion{planar, shift};
}

/**
 * @brief Expresses a world line in the coordinates of a placement.
 * @param frame Local to world mapping.
 * @param line World point and direction.
 * @return Local line or no value for invalid data.
 */
std::optional<DatumLine> LineInFrame(const glm::dmat4& frame, const DatumLine& line) noexcept {
    const auto inverse = Inverse(frame);
    if (!inverse) {
        return {};
    }
    return Carry(*inverse, line);
}

/**
 * @brief Carries an axis from a definition through world space into author coordinates.
 * @param definitionToWorld Definition placement.
 * @param worldToAuthor Authoring transform.
 * @param axis Definition point and direction.
 * @return Axis oriented in world space or no value for a collapsed direction.
 */
std::optional<DatumLine> PlacedAxis(
    const glm::dmat4& definitionToWorld,
    const glm::dmat4& worldToAuthor,
    const DatumLine&  axis) noexcept {
    auto world = Carry(definitionToWorld, axis);
    if (!world) {
        return {};
    }
    const auto direction = UnitAxisDirection(world->direction_, 1.e-9);
    if (!direction) {
        return {};
    }
    world->direction_ = *direction;
    return Carry(worldToAuthor, *world);
}

/**
 * @brief Computes the translation needed to keep a pivot fixed under a linear map.
 * @param map Placement whose translation is ignored.
 * @param pivot Stationary point.
 * @return Finite displacement or no value on invalid input.
 */
std::optional<glm::dvec3> PivotDisplacement(const glm::dmat4& map, glm::dvec3 pivot) noexcept {
    const Point delta = pivot - glm::dmat3(map) * pivot;
    if (!FiniteMap(map) || !Detail::Finite(delta)) {
        return {};
    }
    return delta;
}

}
