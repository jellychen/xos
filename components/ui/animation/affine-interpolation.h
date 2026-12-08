/**
 * @file affine-interpolation.h
 * @brief Prepares shortest-arc interpolation between two affine transforms.
 */

#ifndef NXR_UI_ANIMATION_AFFINE_INTERPOLATION_H
#define NXR_UI_ANIMATION_AFFINE_INTERPOLATION_H

#include "include/core/SkMatrix.h"

#include <array>

namespace XOS::UI::Detail {

/**
 * @brief Decomposes finite affine endpoints once for use by successive animation frames.
 */
class AffineInterpolation final {
public:

    /**
     * @brief Prepare translation, scale, shear and shortest-arc angular components.
     * @param from Initial finite affine matrix.
     * @param to Target finite affine matrix.
     */
    AffineInterpolation(const SkMatrix& from, const SkMatrix& to) noexcept;

    /**
     * @brief Read an affine transform at the requested eased fraction.
     * @param progress Eased fraction, including finite overshoot.
     * @return Sampled matrix, with exact endpoints at zero and one.
     */
    [[nodiscard]] SkMatrix Sample(double progress) const noexcept;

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
