/**
 * @file preetham-sky.h
 * @brief Precomputed daylight parameters for directional sky texture samples.
 */

#ifndef NXR_RENDER_SVM_NODES_PREETHAM_SKY_H
#define NXR_RENDER_SVM_NODES_PREETHAM_SKY_H

#include "../../core/pixel-size.h"

#include <glm/vec3.hpp>

#include <array>
#include <vector>

namespace XOS::Nerion::Detail {
namespace Preetham {

/**
 * @brief Rows converting CIE XYZ with a D65 white point to linear Rec.709.
 */
static constexpr std::array<glm::vec3, 3> kRgbRows{
    glm::vec3{ 3.24096994f, -1.53738318f, -0.49861076f},
    glm::vec3{-0.96924364f,   1.8759675f,  0.04155506f},
    glm::vec3{ 0.05563008f, -0.20397696f,  1.05697151f}
};

}  // namespace Preetham

/**
 * @brief Fit a Preetham daylight distribution once per sun direction and turbidity.
 * @details The host evaluator and the material compiler share these coefficients.
 * Rebuild the fit when either parameter changes. Samples can run concurrently.
 */
struct PreethamSky final {
    /**
     * @brief Horizon amplitude and exponent in luminance Y and chromaticities x, y.
     */
    glm::vec3 a_, b_;

    /**
     * @brief Circumsolar amplitude, angular exponent and squared cosine weight in Y, x, y.
     */
    glm::vec3 c_, d_, e_;

    /**
     * @brief Zenith Y, x, y divided by the corresponding directional factors.
     */
    glm::vec3 scale_;

    /**
     * @brief Sine and cosine of solar zenith followed by azimuth from +Y towards +X in radians.
     */
    glm::vec3 sun_angles_;

    /**
     * @brief Prepare the atmosphere and normalize each channel at the zenith.
     * @param sunDirection Unit vector towards the sun in the Z-up texture frame.
     * @param turbidity Atmospheric turbidity in the closed interval [1, 10].
     */
    PreethamSky(glm::vec3 sunDirection, float turbidity) noexcept;

    /**
     * @brief Sample the sky with an explicit vector or the generated texture coordinates.
     * @param direction Finite Z-up vector with its original length preserved.
     * @param forward Use the raster angular convention and retain signed RGB components.
     * @return Scene-linear RGB with an unbounded upper range.
     */
    [[nodiscard]] glm::vec3 Evaluate(glm::vec3 direction, bool forward) const noexcept;

    /**
     * @brief Bake an unmapped world sky with the zenith at the top of the image.
     * @param size Validated panorama dimensions in pixels, each in [1, 4096].
     * @param strength Uniform background multiplier applied to linear RGB.
     * @return Owned, tightly packed RGB samples in top-down row-major order.
     * @throws std::bad_alloc If the image or longitude table cannot be allocated.
     */
    [[nodiscard]] std::vector<float> Panorama(PixelSize size, float strength) const;
};

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_SVM_NODES_PREETHAM_SKY_H
