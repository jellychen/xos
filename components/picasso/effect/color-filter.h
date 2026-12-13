/**
 * @file color-filter.h
 * @brief Pointwise color processing for premultiplied CPU images.
 */

#ifndef XOS_PICASSO_EFFECT_COLOR_FILTER_H
#define XOS_PICASSO_EFFECT_COLOR_FILTER_H

#include "../images/image.h"

#include <array>

namespace XOS::Picasso {

namespace Xpu::Detail {
struct LayerEffects;
}

/**
 * @brief Transforms straight RGBA through a row-major 4 by 5 matrix.
 * @details Each row contains four RGBA weights and a bias in normalized [0, 1] units.
 * Output channels are clamped before conversion back to premultiplied storage.
 */
class ColorFilter {
public:

    /**
     * @brief Constructs a filter from a finite RGBA matrix.
     * @param matrix Four consecutive rows of five coefficients.
     * @throws std::invalid_argument If any coefficient is nonfinite.
     */
    explicit ColorFilter(const std::array<double, 20>& matrix);

    /**
     * @brief Replaces RGB with weighted luminance and preserves alpha.
     * @return Grayscale filter.
     */
    [[nodiscard]] static ColorFilter Grayscale() noexcept;

    /**
     * @brief Interpolates between grayscale and the original RGB.
     * @param amount Saturation multiplier, with zero grayscale and one identity.
     * @return Color filter preserving alpha.
     * @throws std::invalid_argument If the multiplier is negative or nonfinite.
     */
    [[nodiscard]] static ColorFilter Saturation(double amount);

    /**
     * @brief Inverts straight RGB while preserving alpha.
     * @return RGB inversion filter.
     */
    [[nodiscard]] static ColorFilter Invert() noexcept;

    /**
     * @brief Multiply straight RGB by a nonnegative exposure factor.
     * @param amount Brightness multiplier, one for identity.
     * @return A filter evaluated in normalized straight RGBA.
     * @throws std::invalid_argument Negative, nonfinite or excessive multiplier.
     */
    [[nodiscard]] static ColorFilter Brightness(double amount);

    /**
     * @brief Scale straight RGB around mid-gray.
     * @param amount Contrast multiplier, zero for flat gray and one for identity.
     * @return A filter evaluated in normalized straight RGBA.
     * @throws std::invalid_argument Negative, nonfinite or excessive multiplier.
     */
    [[nodiscard]] static ColorFilter Contrast(double amount);

    /**
     * @brief Scale alpha before repremultiplying the straight color.
     * @details Round the new alpha to a byte first, then scale each stored color
     * by the ratio of new to original alpha. Exact half levels round upward.
     * @param amount Alpha multiplier in [0, 1].
     * @return A filter evaluated in normalized straight RGBA.
     * @throws std::invalid_argument Nonfinite or out-of-range multiplier.
     */
    [[nodiscard]] static ColorFilter Opacity(double amount);

    /**
     * @brief Interpolate between the original colors and a warm sepia transform.
     * @param amount Strength in [0, 1], zero for identity.
     * @return A filter evaluated in normalized straight RGBA.
     * @throws std::invalid_argument Nonfinite or out-of-range strength.
     */
    [[nodiscard]] static ColorFilter Sepia(double amount);

    /**
     * @brief Rotate hue in straight RGB while retaining the input alpha.
     * @param radians Signed rotation angle in radians.
     * @return A filter evaluated in normalized straight RGBA.
     * @throws std::invalid_argument Nonfinite rotation angle.
     */
    [[nodiscard]] static ColorFilter HueRotate(double radians);

    /**
     * @brief Converts the image in place.
     * @param image Writable image with premultiplied pixels.
     */
    void Apply(Image& image) const noexcept;

    /**
     * @brief Filters directly from a matching source image into a destination.
     * @param source Input pixels.
     * @param destination Matching output. It may share storage with the input.
     * @throws std::invalid_argument If image extents differ.
     */
    void Apply(const Image& source, Image& destination) const;

private:

    /**
     * @brief Share the selected integer kernel with the layer encoder.
     */
    friend struct Xpu::Detail::LayerEffects;

    /**
     * @brief Transforms equally sized ranges that are identical or disjoint.
     * @param source Readable premultiplied pixels.
     * @param destination Writable premultiplied pixels.
     */
    void ApplyPixels(std::span<const std::uint32_t> source, std::span<std::uint32_t> destination)
        const noexcept;

    /**
     * @brief Selects the pixel kernel for a filter.
     */
    enum class Kind {
        /**
         * @brief Apply the stored four-row matrix in straight color space.
         */
        MATRIX,

        /**
         * @brief Apply a common gain and alpha-weighted bias to all color channels.
         */
        RGB_SCALE,

        /**
         * @brief Quantize the new alpha before rescaling each premultiplied color.
         */
        OPACITY,

        /**
         * @brief Select one input channel per output color while preserving alpha.
         */
        REMAP,

        /**
         * @brief Compute luminance and preserve alpha.
         */
        GRAYSCALE,

        /**
         * @brief Subtract each premultiplied color channel from alpha.
         */
        INVERT,

        /**
         * @brief Apply an exactly representable saturation multiplier in premultiplied space.
         */
        SATURATION,

        /**
         * @brief Copy the original pixel values unchanged.
         */
        IDENTITY,
    };

    /**
     * @brief Creates a filter with a specialized pixel kernel.
     * @param kind Specialized transform selected by its public factory.
     */
    explicit ColorFilter(Kind kind) noexcept;

    /**
     * @brief Four rows of straight RGBA weights and biases.
     */
    std::array<double, 20> matrix_{};

    /**
     * @brief Pixel kernel corresponding to the configured transform.
     */
    Kind kind_ = Kind::MATRIX;

    /**
     * @brief Saturation factor in units of 1/256 for the integer kernel.
     */
    int saturation_ = 256;

    /**
     * @brief Channel gain and straight-color bias in signed units of 1/512.
     */
    int gain_ = 512, bias_ = 0;

    /**
     * @brief Source bit offsets for the blue, green and red output bytes.
     */
    std::array<unsigned, 3> shifts_{0, 8, 16};
};

}

#endif
