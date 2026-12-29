/**
 * @file affine-interpolation.h
 * @brief Prepares shortest-arc interpolation between two affine transforms.
 */

#ifndef NXR_UI_VIEW_ANIMATION_AFFINE_INTERPOLATION_H
#define NXR_UI_VIEW_ANIMATION_AFFINE_INTERPOLATION_H

#include "include/core/SkMatrix.h"

#include <array>
#include <optional>

namespace XOS::UI::Detail {

/**
 * @brief Decomposes finite affine endpoints once for use by successive animation frames.
 */
class AffineInterpolation final {
public:

    /**
     * @brief Velocity per normalized duration in the interpolation's affine coordinate space.
     */
    using Velocity = std::array<double, 6>;

    /**
     * @brief Prepare translation, scale, shear and shortest-arc angular components.
     * @param from Initial finite affine matrix.
     * @param to Target finite affine matrix.
     * @param rotation Rotation applied to the content.
     */
    AffineInterpolation(
        const SkMatrix&       from,
        const SkMatrix&       to,
        std::optional<double> rotation = {}) noexcept;

    /**
     * @brief Set only the requested linear components, retaining the current offset and shear.
     * @param base Base.
     * @param scale Scale factor applied to local coordinates.
     * @param rotation Rotation applied to the content.
     * @return Matrix assembled from the supplied transform components.
     */
    static SkMatrix WithComponents(
        const SkMatrix&       base,
        std::optional<float>  scale,
        std::optional<double> rotation) noexcept;

    /**
     * @brief Project sampled motion into the new interpolation's coordinate space.
     * @param before Matrix just before the interrupted sample.
     * @param after Matrix just after the interrupted sample.
     * @param interval Normalized time between those samples, strictly positive.
     * @return Incoming velocity, preserving translation, scale and angular motion.
     */
    [[nodiscard]] Velocity
    MeasureVelocity(const SkMatrix& before, const SkMatrix& after, double interval) noexcept;

    /**
     * @brief Read an affine transform at the requested eased fraction.
     * @param progress Eased fraction, including finite overshoot.
     * @return Sampled matrix, with exact endpoints at zero and one.
     */
    [[nodiscard]] SkMatrix Sample(double progress) const noexcept;

    /**
     * @brief Sample with the residual motion of the interrupted transition.
     * @param progress Eased fraction, including finite overshoot.
     * @param velocity Incoming velocity from MeasureVelocity, or null.
     * @param weight Spring contribution of the incoming velocity at the current time.
     * @return Sampled matrix.
     */
    [[nodiscard]] SkMatrix Sample(double progress, const Velocity* velocity, double weight)
        const noexcept;

private:

    /**
     * @brief Components ordered as translation x/y, rotation, scale x/y, and horizontal shear.
     */
    using Components = std::array<double, 6>;

    /**
     * @brief Factor the linear block into a rotation and an upper-triangular matrix.
     * @param matrix Finite affine matrix to factor.
     * @param components Receives the factors when the linear block is nonsingular.
     * @return True if a nonsingular factorization was available.
     */
    static bool Decompose(const SkMatrix& matrix, Components& components) noexcept;

    /**
     * @brief Original starting matrix for exact endpoints and degenerate interpolation.
     */
    SkMatrix from_;

    /**
     * @brief Original destination for exact endpoints and degenerate interpolation.
     */
    SkMatrix to_;

    /**
     * @brief Starting components when both endpoints could be factored.
     */
    Components start_{};

    /**
     * @brief Ending components with the rotation unwrapped relative to the start.
     */
    Components end_{};

    /**
     * @brief True when the sample can interpolate affine components.
     */
    bool decomposed_;
};

}

#endif
