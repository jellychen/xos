/**
 * @file affine-interpolation.cc
 * @brief Interpolates affine transforms while preserving rigid rotation.
 */

#include "affine-interpolation.h"

#include <cmath>
#include <limits>
#include <numbers>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Order of factors in a decomposed transform.
 */
enum Component : std::size_t {
    /**
     * @brief Horizontal displacement in logical pixels.
     */
    TRANSLATION_X,

    /**
     * @brief Vertical displacement in logical pixels.
     */
    TRANSLATION_Y,

    /**
     * @brief Orientation in radians.
     */
    ROTATION,

    /**
     * @brief Scale of the first basis vector.
     */
    SCALE_X,

    /**
     * @brief Scale perpendicular to the first basis vector, including reflection.
     */
    SCALE_Y,

    /**
     * @brief Projection of the second basis vector onto the first.
     */
    SHEAR,
};

}

/**
 * @brief Store the endpoints and prepare aligned decompositions when both are invertible.
 * @param from Finite starting affine matrix.
 * @param to Finite target affine matrix.
 * @param rotation Rotation applied to the content.
 */
AffineInterpolation::AffineInterpolation(
    const SkMatrix&       from,
    const SkMatrix&       to,
    std::optional<double> rotation) noexcept
    : from_(from), to_(to), decomposed_(Decompose(from_, start_) && Decompose(to_, end_)) {
    if (decomposed_) {
        /*
         * An explicitly requested turn (e.g. 360 degrees) cannot be inferred from a matrix.
         */
        end_[ROTATION] = rotation.value_or(
            start_[ROTATION] +
            std::remainder(end_[ROTATION] - start_[ROTATION], 2 * std::numbers::pi));
        decomposed_ = start_[ROTATION] != end_[ROTATION];
    }
}

/**
 * @brief Set only the requested linear components, retaining the current offset and shear.
 * @param base Base.
 * @param scale Scale factor applied to local coordinates.
 * @param rotation Rotation applied to the content.
 * @return Matrix assembled from the supplied transform components.
 */
SkMatrix AffineInterpolation::WithComponents(
    const SkMatrix&       base,
    std::optional<float>  scale,
    std::optional<double> rotation) noexcept {
    Components parts{};
    if (!Decompose(base, parts)) {
        /*
         * A fully collapsed transform has no observable orientation.
         */
        parts[SCALE_X] = parts[SCALE_Y] = 0;
    }
    const double angle  = rotation.value_or(parts[ROTATION]);
    const double cosine = std::cos(angle);
    const double sine   = std::sin(angle);
    const double x      = scale ? *scale : parts[SCALE_X];
    const double y      = scale ? *scale : parts[SCALE_Y];
    return SkMatrix::MakeAll(
        cosine * x,
        cosine * parts[SHEAR] - sine * y,
        base.getTranslateX(),
        sine * x,
        sine * parts[SHEAR] + cosine * y,
        base.getTranslateY(),
        0,
        0,
        1);
}

/**
 * @brief Project both basis vectors onto a rotated orthonormal basis.
 * @param matrix Source affine matrix.
 * @param components Receives translation and factors in decomposition order.
 * @return False if neither basis vector defines a direction.
 */
bool AffineInterpolation::Decompose(const SkMatrix& matrix, Components& components) noexcept {
    const double a           = matrix.getScaleX();
    const double b           = matrix.getSkewY();
    const double c           = matrix.getSkewX();
    const double d           = matrix.getScaleY();
    const double determinant = a * d - b * c;
    const double scaleX      = std::hypot(a, b);
    if (scaleX == 0) {
        const double scaleY = std::hypot(c, d);
        if (scaleY == 0) {
            return false;
        }
        components = {
            matrix.getTranslateX(), matrix.getTranslateY(), std::atan2(-c, d), 0, scaleY, 0};
        return true;
    }
    components = {
        matrix.getTranslateX(),
        matrix.getTranslateY(),
        std::atan2(b, a),
        scaleX,
        determinant / scaleX,
        (a * c + b * d) / scaleX};
    return true;
}

/**
 * @brief Transfer the velocity in decomposed coordinates or raw coefficients at singularities.
 * @param before Matrix sampled before the interruption.
 * @param after Matrix sampled after the interruption.
 * @param interval Normalized time between the sampled matrices.
 * @return Difference per normalized duration in this interpolation's coordinate space.
 */
AffineInterpolation::Velocity AffineInterpolation::MeasureVelocity(
    const SkMatrix& before,
    const SkMatrix& after,
    double          interval) noexcept {
    Components first;
    Components last;

    /*
     * Preserve the explicitly resolved angle if the new tween already has a decomposition.
     */
    decomposed_ = (decomposed_ || (Decompose(from_, start_) && Decompose(to_, end_))) &&
                  Decompose(before, first) && Decompose(after, last);
    if (decomposed_) {
        constexpr auto turn = 2 * std::numbers::pi;
        last[ROTATION] = first[ROTATION] + std::remainder(last[ROTATION] - first[ROTATION], turn);
    } else {
        for (std::size_t index = 0; index < first.size(); ++index) {
            first[index] = before[index];
            last[index]  = after[index];
        }
    }
    Velocity velocity;
    for (std::size_t index = 0; index < velocity.size(); ++index) {
        velocity[index] = (last[index] - first[index]) / interval;
    }
    return velocity;
}

/**
 * @brief Rebuild the transform or interpolate its coefficients at a singular endpoint.
 * @param progress Eased fraction between the endpoints, allowing overshoot.
 * @return Finite affine result, falling back to an endpoint for unrepresentable coefficients.
 */
SkMatrix AffineInterpolation::Sample(double progress) const noexcept {
    return Sample(progress, nullptr, 0);
}

/**
 * @brief Add residual velocity in affine coordinates before rebuilding the matrix.
 * @param progress Eased fraction between the endpoints.
 * @param velocity Optional velocity measured in this interpolation's coordinate space.
 * @param weight Displacement produced by a unit of incoming velocity.
 * @return Finite affine result.
 */
SkMatrix AffineInterpolation::Sample(double progress, const Velocity* velocity, double weight)
    const noexcept {
    const bool moving = velocity && weight != 0;
    if ((progress == 0 && !moving) || !std::isfinite(progress)) {
        return from_;
    }
    if (progress == 1 && !moving) {
        return to_;
    }

    /*
     * Keep the six computations in double until the result is validated for Skia's scalar type.
     */
    std::array<double, 6> matrix;
    if (decomposed_) {
        const auto lerp = [&](Component component) {
            const auto value = std::lerp(start_[component], end_[component], progress);
            return moving ? value + (*velocity)[component] * weight : value;
        };
        const auto angle  = lerp(ROTATION);
        const auto cosine = std::cos(angle);
        const auto sine   = std::sin(angle);
        const auto scaleX = lerp(SCALE_X);
        const auto scaleY = lerp(SCALE_Y);
        const auto shear  = lerp(SHEAR);
        matrix            = {
            cosine * scaleX,
            cosine * shear - sine * scaleY,
            lerp(TRANSLATION_X),
            sine * scaleX,
            sine * shear + cosine * scaleY,
            lerp(TRANSLATION_Y)};
    } else {
        for (std::size_t index = 0; index < matrix.size(); ++index) {
            matrix[index] = std::lerp(double{from_[index]}, double{to_[index]}, progress);
            if (moving) {
                matrix[index] += (*velocity)[index] * weight;
            }
        }
    }
    for (const auto value : matrix) {
        if (!(std::abs(value) <= std::numeric_limits<float>::max())) {
            return progress < .5 ? from_ : to_;
        }
    }
    return SkMatrix::MakeAll(
        static_cast<float>(matrix[0]),
        static_cast<float>(matrix[1]),
        static_cast<float>(matrix[2]),
        static_cast<float>(matrix[3]),
        static_cast<float>(matrix[4]),
        static_cast<float>(matrix[5]),
        0,
        0,
        1);
}

}
