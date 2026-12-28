/**
 * @file body-motion.cc
 * @brief Resolves direct and decomposed boundary placements without heap scratch.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "body-motion.h"

#include "solid/affine/orthogonal.h"
#include "solid/affine/principal-scales.h"
#include "solid/datum/tolerance.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace XOS::TS::Solid::Detail {

namespace {
using Point            = glm::dvec3;
constexpr double kZero = 1.e-12;

/**
 * @brief Checks for a right-handed frame meeting the reference angular threshold.
 * @param axes Linear columns.
 * @return True for the one-stage path.
 */
bool Direct(const glm::dmat3& axes) noexcept {
    const auto normal = glm::cross(axes[0], axes[1]);
    const auto z      = axes[2];
    if (!(std::abs(glm::dot(axes[0], axes[1])) < kZero && glm::dot(normal, z) > 0.)) {
        return false;
    }
    const auto   cross = glm::cross(normal, z);
    const double sine =
        std::sqrt(glm::dot(cross, cross) / glm::dot(normal, normal) / glm::dot(z, z));
    return std::asin(sine) <= 1.e-4 * std::numbers::pi / 180.;
}

/**
 * @brief Matches the componentwise reference identity test.
 * @param value Position or direction.
 * @param expected Corresponding identity vector.
 * @return True for an unchanged vector.
 */
bool Unchanged(Point value, Point expected) noexcept {
    return glm::all(glm::greaterThanEqual(value, expected - kZero)) &&
           glm::all(glm::lessThanEqual(value, expected + kZero));
}

/**
 * @brief Applies one SMLib homogeneous control transform in Cartesian coordinates.
 * @param points Rational net or control polygon.
 * @param linear Linear columns with the scale already applied.
 * @param offset Cartesian displacement.
 */
void TransformNet(std::span<glm::dvec4> points, const glm::dmat3& linear, Point offset) noexcept {
    for (auto& h : points) {
        const auto p = Point(h) / h.w;
        const auto q = p.x * linear[0] + p.y * linear[1] + p.z * linear[2] + offset;
        h            = {q * h.w, h.w};
    }
}

/**
 * @brief Constructs the local XY reflection used by GetMirrorMatrix.
 * @details Both SVD reflections precede translation. The inverse frame reconstructs its
 * third axis from its first two columns, as in SmAxis2Placement::Invert and GetMatrix.
 * @param frame Proper rotation about world zero.
 * @return Forward frame times Z reflection times inverse frame.
 */
glm::dmat3 MirrorMatrix(const glm::dmat3& frame) noexcept {
    auto inverse = glm::transpose(frame);
    inverse[2]   = glm::cross(inverse[0], inverse[1]);
    inverse[2] /= glm::length(inverse[2]);
    glm::dmat3 result;
    for (int i = 0; i < 3; ++i) {
        const auto v = inverse[i];
        result[i]    = v.x * frame[0] + v.y * frame[1] - v.z * frame[2];
    }
    return result;
}
}

/**
 * @brief Computes the positive scales and canonical axes before resolving reflection.
 * @param axes Input frame.
 * @param factors Diagonal factors.
 * @param offset Translation.
 * @return True for finite scales and independent axes.
 */
bool MotionStep::Set(glm::dmat3 axes, Point factors, Point offset) noexcept {
    shift_ = offset;
    for (int i = 0; i < 3; ++i) {
        const double length = glm::length(axes[i]);
        scale_[i]           = length * factors[i];
        if (!(scale_[i] > 0. && std::isfinite(scale_[i]))) {
            return false;
        }
        frame_[i] = axes[i] / length;
    }
    auto& x = frame_[0];
    auto& y = frame_[1];
    auto& z = frame_[2];
    mirror_ = glm::dot(glm::cross(x, y), z) < 0.;
    for (auto* axis : {&x, &y}) {
        if (std::abs(glm::dot(*axis, *axis) - 1.) > kZero / 100. && !Unitize(*axis)) {
            return false;
        }
    }
    if (std::abs(glm::dot(x, y)) > kZero) {
        if (!OrthogonalFrame(x, y, z)) {
            return false;
        }
    }
    z = glm::cross(x, y);
    z /= glm::length(z);
    const auto delta     = glm::abs(scale_ - 1.);
    const auto tolerance = kZero * (1. + std::max({scale_.x, scale_.y, scale_.z}));
    identity_            = delta.x + delta.y + delta.z < tolerance && Unchanged(shift_, {}) &&
                Unchanged(x, {1., 0., 0.}) && Unchanged(y, {0., 1., 0.});
    return std::isfinite(glm::dot(z, z));
}

/**
 * @brief Evaluates the offset first for vertices and omits it for directions.
 * @param p Model coordinates.
 * @param direction Whether the input is a vector.
 * @return Rotated, scaled and optionally mirrored coordinates.
 */
Point MotionStep::Apply(Point p, bool direction) const noexcept {
    const Point origin = direction ? Point{} : shift_;
    if (!identity_) {
        p *= scale_;
        p = origin + p.x * frame_[0] + p.y * frame_[1] + p.z * frame_[2];
    }
    if (mirror_) {
        p -= 2. * glm::dot(p - origin, frame_[2]) * frame_[2];
    }
    return p;
}

/**
 * @brief Resolves the direct branch or the two orthogonal SVD factors.
 * @param matrix Column-major affine placement.
 * @return Ordered operations or no value for invalid inputs.
 */
std::optional<BodyMotion> BodyMotion::Create(const glm::dmat4& matrix) noexcept {
    for (int i = 0; i < 4; ++i) {
        const auto v = matrix[i];
        if (!(std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) &&
              v.w == double(i == 3))) {
            return {};
        }
    }
    glm::dmat3 first(matrix), last;
    const auto determinant = glm::determinant(first);
    if (!std::isfinite(determinant) || determinant == 0.) {
        return {};
    }
    BodyMotion  motion;
    auto&       steps = motion.steps_;
    const Point shift(matrix[3]);
    if (Direct(first)) {
        if (!steps[0].Set(first, Point(1.), shift)) {
            return {};
        }
    } else {
        Point scales;
        if (!PrincipalScales(first, scales, last) || !steps[0].Set(first, Point(1.), {})) {
            return {};
        }
        const bool mirror = glm::determinant(last) < 0.;
        if (!steps[1].Set(last, scales, mirror ? Point{} : shift) ||
            (mirror && !steps[2].Set(glm::dmat3(1.), Point(1.), shift))) {
            return {};
        }
    }
    if (motion.Reversed() != (determinant < 0.)) {
        return {};
    }
    return motion;
}

/**
 * @brief Tests the complete chain including mirror operations.
 * @return True for a no-op.
 */
bool BodyMotion::IsIdentity() const noexcept {
    return std::ranges::all_of(
        steps_, [](const MotionStep& step) { return step.identity_ && !step.mirror_; });
}

/**
 * @brief Combines the parity of both frame reflections.
 * @return True if the final orientation changes.
 */
bool BodyMotion::Reversed() const noexcept {
    return steps_[0].mirror_ != steps_[1].mirror_;
}

/**
 * @brief Accumulates the box before each mirror as required by the scale-aware tolerance mode.
 * @param vertices Checked vertices updated in place.
 * @param zone Last scaled tolerance.
 * @return True for finite output.
 */
bool BodyMotion::Place(std::span<Point> vertices, double& zone) const noexcept {
    if (vertices.empty()) {
        return false;
    }
    for (unsigned i = 0; i < steps_.size(); ++i) {
        auto       step   = steps_[i];
        const bool mirror = step.mirror_;
        step.mirror_      = false;
        if (!step.identity_) {
            Point low(std::numeric_limits<double>::max()), high = -low;
            for (auto& p : vertices) {
                p = step.Apply(p);
                if (!std::isfinite(glm::dot(p, p))) {
                    return false;
                }
                low  = glm::min(low, p);
                high = glm::max(high, p);
            }
            if (i < 2) {
                zone = ZoneToleranceForSize(glm::length(high - low));
            }
        }
        if (mirror) {
            step.identity_ = true;
            step.mirror_   = true;
            for (auto& p : vertices) {
                p = step.Apply(p);
            }
        }
    }
    return zone > 0. && zone <= 1.;
}

/**
 * @brief Exposes the factorization without copying the frames.
 * @return Ordered stages retained by this motion.
 */
std::span<const MotionStep> BodyMotion::Steps() const noexcept {
    return steps_;
}

/**
 * @brief Reweights the Cartesian controls separately for placement and mirror operations.
 * @param controls Weighted points updated in place.
 */
void MotionStep::MapControls(std::span<glm::dvec4> controls) const noexcept {
    if (!identity_) {
        auto linear = frame_;
        for (int i = 0; i < 3; ++i) {
            linear[i] *= scale_[i];
        }
        TransformNet(controls, linear, shift_);
    }
    if (mirror_) {
        TransformNet(controls, MirrorMatrix(frame_), {});
    }
}

/**
 * @brief Reweights after each individual transform, including mirror and final translation.
 * @param controls Weighted control net in place.
 */
void BodyMotion::MapControls(std::span<glm::dvec4> controls) const noexcept {
    for (const auto& step : steps_) {
        step.MapControls(controls);
    }
}

/**
 * @brief Moves the frame without folding a mirror into its face orientation.
 * @param plane Original frame.
 * @return Placed frame before normalization.
 */
PlaneForm BodyMotion::Plane(PlaneForm plane) const noexcept {
    for (const auto& step : steps_) {
        plane.origin_ = step.Apply(plane.origin_);
        plane.du_     = step.Apply(plane.du_, true);
        plane.dv_     = step.Apply(plane.dv_, true);
    }
    return plane;
}

}
