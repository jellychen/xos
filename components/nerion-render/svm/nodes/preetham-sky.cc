/**
 * @file preetham-sky.cc
 * @brief Fit daylight luminance and chromaticity and evaluate the Perez sky distribution.
 */

#include "preetham-sky.h"
#include "../../core/parallel-work.h"

#include <glm/common.hpp>
#include <glm/exponential.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Zenith angle of a horizontal direction, in radians.
 */
constexpr float kHalfPi = std::numbers::pi_v<float> * 0.5f;

/**
 * @brief Recover a polar angle while absorbing roundoff at either pole.
 * @param cosine Direction cosine along the polar axis.
 * @return Angle from zero through pi in radians.
 */
float PolarAngle(float cosine) noexcept {
    return std::acos(std::clamp(cosine, -1.f, 1.f));
}

/**
 * @brief Evaluate the paired zenith chromaticity polynomials from Preetham et al. (1999).
 * @param zenith Solar zenith angle in radians.
 * @param turbidity Atmospheric turbidity in [1, 10].
 * @return CIE x and y at the zenith.
 */
glm::vec2 ZenithChromaticity(float zenith, float turbidity) noexcept {
    /*
     * Store each cubic coefficient as an (x, y) pair. The three polynomials
     * multiply the quadratic, linear and constant powers of turbidity.
     */
    const float square    = zenith * zenith;
    const float cube      = square * zenith;
    const auto  quadratic = cube * glm::vec2{0.00166f, 0.00275f} -
                           square * glm::vec2{0.00375f, 0.00610f} +
                           zenith * glm::vec2{0.00209f, 0.00317f};
    const auto linear = cube * glm::vec2{-0.02903f, -0.04214f} +
                        square * glm::vec2{0.06377f, 0.08970f} -
                        zenith * glm::vec2{0.03202f, 0.04153f} + glm::vec2{0.00394f, 0.00516f};
    const auto constant = cube * glm::vec2{0.11693f, 0.15346f} -
                          square * glm::vec2{0.21196f, 0.26756f} +
                          zenith * glm::vec2{0.06052f, 0.06670f} + glm::vec2{0.25886f, 0.26688f};
    return quadratic * (turbidity * turbidity) + linear * turbidity + constant;
}

/**
 * @brief Evaluate the Perez horizon factors shared by a ring of constant elevation.
 * @param sky Fitted atmospheric coefficients.
 * @param zenith Viewing zenith angle in radians.
 * @return Horizon amplitudes in Y, x, y order.
 */
glm::vec3 Horizon(const PreethamSky& sky, float zenith) noexcept {
    /*
     * Only the vertical denominator stops one milliradian above the horizon.
     * Preserve the original zenith for the angular distance from the sun.
     */
    const float vertical = std::cos(std::min(zenith, kHalfPi - 0.001f));
    return 1.f + sky.a_ * glm::exp(sky.b_ / vertical);
}

/**
 * @brief Evaluate the directional scattering lobe around the sun.
 * @param sky Fitted atmospheric coefficients.
 * @param separation Angle from the sun in radians.
 * @param cosine Cosine of that angle, available directly in the panorama loop.
 * @return Angular amplitudes in Y, x, y order.
 */
glm::vec3 Scattering(const PreethamSky& sky, float separation, float cosine) noexcept {
    return 1.f + sky.c_ * glm::exp(sky.d_ * separation) + sky.e_ * cosine * cosine;
}

/**
 * @brief Convert a normalized sky sample through XYZ into the working color space.
 * @param sample Luminance Y followed by chromaticities x and y.
 * @return Signed linear Rec.709 components before path radiance clipping.
 */
glm::vec3 LinearRgb(glm::vec3 sample) noexcept {
    /*
     * A vanishing chromaticity divisor leaves only the luminance contribution.
     */
    glm::vec3 xyz{0.f, sample.x, 0.f};
    if (sample.z != 0.f && sample.x != 0.f) {
        xyz.x = (sample.y / sample.z) * sample.x;
        xyz.z = ((1.f - sample.y - sample.z) / sample.z) * sample.x;
    }
    const auto& rows = Preetham::kRgbRows;
    return {glm::dot(xyz, rows[0]), glm::dot(xyz, rows[1]), glm::dot(xyz, rows[2])};
}

}  // namespace

/**
 * @brief Fit the analytic daylight model and precompute its zenith normalization.
 * @param sunDirection Unit solar direction in the Z-up sky frame.
 * @param turbidity Atmospheric turbidity in [1, 10].
 */
PreethamSky::PreethamSky(glm::vec3 sunDirection, float turbidity) noexcept {
    /*
     * The five affine fits in A Practical Analytic Model for Daylight,
     * Appendix A, use independent slopes for luminance and each chromaticity.
     */
    a_ = glm::vec3{-1.4630f, -0.2592f, -0.2608f} +
         turbidity * glm::vec3{0.1787f, -0.0193f, -0.0167f};
    b_ = glm::vec3{0.4275f, 0.0008f, 0.0092f} - turbidity * glm::vec3{0.3554f, 0.0665f, 0.0950f};
    c_ = glm::vec3{5.3251f, 0.2125f, 0.2102f} - turbidity * glm::vec3{0.0227f, 0.0004f, 0.0079f};
    d_ = glm::vec3{-2.5771f, -0.8989f, -1.6537f} +
         turbidity * glm::vec3{0.1206f, -0.0641f, -0.0441f};
    e_ = glm::vec3{0.3703f, 0.0452f, 0.0529f} - turbidity * glm::vec3{0.0670f, 0.0033f, 0.0109f};

    /*
     * Cache the solar basis in the texture frame. The fitted luminance
     * carries the sky node's 0.06 intensity scale, independent of x and y.
     */
    const float zenith = PolarAngle(sunDirection.z);
    sun_angles_ = {std::sin(zenith), std::cos(zenith), std::atan2(sunDirection.x, sunDirection.y)};
    const float phase =
        (4.f / 9.f - turbidity / 120.f) * (std::numbers::pi_v<float> - 2.f * zenith);
    const float luminance =
        (4.0453f * turbidity - 4.971f) * std::tan(phase) - 0.2155f * turbidity + 2.4192f;
    const glm::vec3 reference{0.06f * luminance, ZenithChromaticity(zenith, turbidity)};
    scale_ = reference / (Horizon(*this, 0.f) * Scattering(*this, zenith, sun_angles_.y));
}

/**
 * @brief Convert a directional sample of the fitted atmosphere to linear Rec.709.
 * @param direction Finite texture vector in the Z-up frame.
 * @param forward Select raster angular projection and signed color output.
 * @return Scene-linear radiance with negative channels clipped only for path tracing.
 */
glm::vec3 PreethamSky::Evaluate(glm::vec3 direction, bool forward) const noexcept {
    /*
     * Generated mesh coordinates and linked vectors can have arbitrary length.
     * Raster projection uses elevation. The path kernel reads Z as a cosine.
     */
    const float zenith  = forward
                              ? kHalfPi - std::atan2(direction.z, glm::length(glm::vec2{direction}))
                              : PolarAngle(direction.z);
    const float azimuth = forward ? std::atan2(direction.x, direction.y)
                                  : kHalfPi - std::atan2(direction.y, direction.x);

    /*
     * Measure the true scattering angle first. Only the vertical term of the
     * Perez distribution stops one milliradian above the geometric horizon.
     */
    const float alignment = std::sin(zenith) * sun_angles_.x * std::cos(sun_angles_.z - azimuth) +
                            std::cos(zenith) * sun_angles_.y;
    const float separation = PolarAngle(alignment);
    const auto  lobe       = Scattering(*this, separation, std::cos(separation));
    const auto  rgb        = LinearRgb(scale_ * (Horizon(*this, zenith) * lobe));
    return forward ? rgb : glm::max(rgb, 0.f);
}

/**
 * @brief Integrate the default world mapping at equirectangular texel centers.
 * @param size Validated width and height in [1, 4096].
 * @param strength Constant background gain applied after clipping negative channels.
 * @return Scene-linear RGB triples, with the first row nearest the positive Z pole.
 * @throws std::bad_alloc If the sample buffers cannot be allocated.
 */
std::vector<float> PreethamSky::Panorama(PixelSize size, float strength) const {
    /*
     * Generated maps a panorama longitude to (cos(angle), -sin(angle)) in XY.
     * The common latitude scale cancels in atan2. A sun at the zenith makes
     * every column identical, including the two sides of the longitude seam.
     */
    constexpr float    kPi = std::numbers::pi_v<float>;
    std::vector<float> azimuthCosines;
    if (sun_angles_.x != 0.f) {
        azimuthCosines.resize(size.width_);
        for (int x = 0; x < size.width_; ++x) {
            const float angle   = (2.f * (x + 0.5f) / size.width_ - 1.f) * kPi;
            const float azimuth = kHalfPi - std::atan2(-std::sin(angle), std::cos(angle));
            azimuthCosines[x]   = std::cos(sun_angles_.z - azimuth);
        }
    }

    /*
     * Each worker owns complete rows. Recover the angle from the rounded Z
     * component just as a point sample does, especially close to the sun.
     */
    std::vector<float> pixels(std::size_t(size.width_) * size.height_ * 3);
    ParallelForRanges(0, size.height_, 4, [&](int first, int end) {
        auto*      pixel = pixels.data() + std::size_t(first) * size.width_ * 3;
        const auto write = [&](glm::vec3 rgb) {
            *pixel++ = rgb.r;
            *pixel++ = rgb.g;
            *pixel++ = rgb.b;
        };
        for (int y = first; y < end; ++y) {
            const float v        = (y + 0.5f) / size.height_;
            const float zenith   = PolarAngle(std::cos(kPi * v));
            const float radial   = std::sin(zenith) * sun_angles_.x;
            const float axial    = std::cos(zenith) * sun_angles_.y;
            const auto  horizon  = Horizon(*this, zenith);
            const auto  radiance = [&](glm::vec3 lobe) {
                return glm::max(LinearRgb(scale_ * (horizon * lobe)), 0.f) * strength;
            };
            if (radial == 0.f) {
                /*
                 * A polar direction needs just one color conversion per row.
                 */
                const float separation = PolarAngle(axial);
                const auto  rgb = radiance(Scattering(*this, separation, std::cos(separation)));
                for (int x = 0; x < size.width_; ++x) {
                    write(rgb);
                }
                continue;
            }
            for (const float azimuth : azimuthCosines) {
                /*
                 * The spherical dot product already supplies cos(separation).
                 * Clamp roundoff before using it in both angular terms.
                 */
                const float cosine = std::clamp(radial * azimuth + axial, -1.f, 1.f);
                write(radiance(Scattering(*this, std::acos(cosine), cosine)));
            }
        }
    });
    return pixels;
}

}  // namespace XOS::Nerion::Detail
