/**
 * @file paint-source.h
 * @brief Immutable parameters shared by device paint stages.
 */

#ifndef XOS_PICASSO_XPU_CORE_PAINT_SOURCE_H
#define XOS_PICASSO_XPU_CORE_PAINT_SOURCE_H

#include "layer-effects.h"
#include "../../core/gradient.h"

#include <array>

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Borrow source geometry and stop data until encoding finishes on the canvas thread.
 */
struct PaintSource {
    /**
     * @brief Source kind in shader order. Gradient variants are contiguous.
     */
    enum Kind : unsigned {
        /**
         * @brief Use a premultiplied tint directly.
         */
        SOLID,
        /**
         * @brief Project the sample onto a line segment.
         */
        LINEAR,
        /**
         * @brief Solve the moving-circle equation.
         */
        RADIAL,
        /**
         * @brief Normalize the signed polar angle.
         */
        CONIC,
        /**
         * @brief Sample an extended image pattern.
         */
        PATTERN,
        /**
         * @brief Sample a transformed image with clamped taps.
         */
        IMAGE,
        /**
         * @brief Apply a sampled alpha mask to a solid tint.
         */
        MASK
    };

    /**
     * @brief Pack a programmable brush for the shared compositor.
     * @return Operator in the low five bits, independent clip in bit five and solid or transformed
     * paint in bits six and seven.
     */
    [[nodiscard]] unsigned DrawMode() const noexcept {
        return (mode_[0] == SOLID ? 64u : 128u) | (ink_[3] << 5) | mode_[1];
    }

    /**
     * @brief Source kind, operator index, extension rule and interpolation choice.
     */
    std::array<unsigned, 4> mode_{};

    /**
     * @brief Premultiplied color, opacity byte, stop count and independent clip flag.
     */
    std::array<unsigned, 4> ink_{};

    /**
     * @brief Device-to-source x and y rows, including translation and one padding word.
     */
    std::array<float, 4> x_{}, y_{};

    /**
     * @brief Gradient endpoints, with the initial and final radii or angular origin.
     */
    std::array<float, 4> from_{}, to_{};

    /**
     * @brief Original inverse coefficients for samples straddling a texel boundary.
     * @details Copied as opaque bits. A shader can resolve ties using integer arithmetic.
     */
    std::array<double, 6> precise_{};

    /**
     * @brief Low parts of the inverse x and y rows and the two gradient endpoint triples.
     * @details Each row contains three residuals in the same order as its float copy.
     * They are used only when the rounded sample could change a destination byte.
     */
    std::array<float, 12> residuals_{};

    /**
     * @brief Sorted stop list retained by the calling paint through submission.
     */
    std::span<const ColorStop> stops_{};

    /**
     * @brief Validated image passes borrowed until the command is encoded.
     */
    std::span<const LayerEffects> steps_{};

    /**
     * @brief Optional independent gradient or pattern used to tint an image mask.
     */
    const PaintSource* brush_ = nullptr;

    /**
     * @brief Pattern pixels borrowed by a mask brush through device submission.
     */
    const Image* bitmap_ = nullptr;

    /**
     * @brief Encode the endpoint geometry and recover the bits lost in float conversion.
     * @param from Initial center in paint coordinates.
     * @param to Final center in paint coordinates.
     * @param first Initial radius or angular offset in radians.
     * @param second Final radius, zero for a linear or conic gradient.
     * @pre Map has already recorded the device-to-paint transform.
     */
    void SetGradientGeometry(Point from, Point to, double first, double second) noexcept {
        from_ = {float(from.x_), float(from.y_), float(first), 0};
        to_   = {float(to.x_), float(to.y_), float(second), 0};
        const std::array<double, 6> endpoints{from.x_, from.y_, first, to.x_, to.y_, second};
        for (std::size_t i = 0; i < endpoints.size(); ++i) {
            residuals_[i]     = float(precise_[i] - float(precise_[i]));
            residuals_[6 + i] = float(endpoints[i] - float(endpoints[i]));
        }
    }

    /**
     * @brief Pack the inverse mapping once per draw.
     * @param matrix Maps local pixel centers into paint space.
     */
    void Map(const Affine& matrix) noexcept {
        precise_ = {matrix.xx_, matrix.xy_, matrix.tx_, matrix.yx_, matrix.yy_, matrix.ty_};
        x_       = {float(matrix.xx_), float(matrix.xy_), float(matrix.tx_), 0};
        y_       = {float(matrix.yx_), float(matrix.yy_), float(matrix.ty_), 0};
    }
};

}

#endif
