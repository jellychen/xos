/**
 * @file three-clear-sky.h
 * @brief Reconstruct daylight from the authored Sky uniforms for the scene audit.
 * @details Integrates the clear-air component of the r187 daylight model in
 * linear radiance. Clouds and any separate volumetric layers are not included.
 */

#ifndef NERION_TESTS_THREE_CLEAR_SKY_H
#define NERION_TESTS_THREE_CLEAR_SKY_H

#include "../../components/nerion/scene/ibl/environment.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <numbers>
#include <vector>

namespace XOS::Nerion::test {

/**
 * @brief Bake a camera-independent environment before rendering a captured scene.
 * @param inputs Sun XYZ, molecular density, turbidity, particle density,
 *               phase asymmetry and solar disc visibility.
 * @return Radiance shared by background and material illumination on the selected device.
 */
inline std::shared_ptr<const Environment> BakeClearSky(const std::array<float, 8>& inputs) {
    constexpr double pi = std::numbers::pi;
    constexpr int width = 1024, height = width / 2;
    const double norm = std::max(1.e-12, std::hypot(double(inputs[0]), inputs[1], inputs[2]));
    const double sun = std::clamp(inputs[1] / norm, -1., 1.);
    const double power = 1000 * std::max(0., 1 - std::exp((std::acos(sun) - pi / 1.95) / 1.5));
    const double horizon = std::min(1., std::pow(1 - sun, 5));
    const double g = std::clamp<double>(inputs[6], -0.999, 0.999);
    /*
     * Optical extinction at 680, 550 and 450 nm. The aerosol and molecular
     * path lengths differ, but remain constant along each latitude ring.
     */
    constexpr std::array molecular{5.804543e-6, 1.356291e-5, 3.026590e-5};
    constexpr std::array aerosol{1.839992e14, 2.779802e14, 4.079048e14};
    constexpr std::array night{0., 0.0003, 0.00075};
    std::vector<float> rgb(width * height * 3);
    for (int row = 0; row < height; ++row) {
        const double zenith = pi * (row + 0.5) / height;
        const double angle = std::min(zenith, pi / 2);
        const double mass = 1 / (std::cos(angle) + 0.15 * std::pow(93.885 - angle * 180 / pi, -1.253));
        std::array<double, 3> transmission{}, fraction{};
        for (int c = 0; c < 3; ++c) {
            const double r = molecular[c] * std::max(0., inputs[3] + std::expm1(std::min(0.f, inputs[1]) / 450000.));
            const double m = aerosol[c] * 8.68e-19 * std::max(0.f, inputs[4]) * std::max(0.f, inputs[5]);
            transmission[c] = std::exp(-mass * (8400 * r + 1250 * m));
            fraction[c] = r / std::max(1.e-24, r + m);
        }
        /*
         * Evaluate the scattering angle independently of the camera. No
         * framebuffer, reference pixel or scene identifier is an input.
         */
        for (int col = 0; col < width; ++col) {
            const double longitude = 2 * pi * ((col + 0.5) / width - 0.5);
            const double dot = std::cos(zenith) * sun + std::sin(zenith) *
                (inputs[0] * std::cos(longitude) + inputs[2] * std::sin(longitude)) / norm;
            const double ray = 3 * (1 + 0.25 * (dot + 1) * (dot + 1)) / (16 * pi);
            const double mie = (1 - g * g) / (4 * pi * std::pow(1 + g * g - 2 * g * dot, 1.5));
            const double disc = inputs[7] * std::clamp((dot - 0.999956677) * 50000, 0., 1.);
            for (int c = 0; c < 3; ++c) {
                const double t = transmission[c];
                const double scattered = power * std::lerp(mie, ray, fraction[c]);
                const double sky = std::pow(scattered * (1 - t), 1.5) *
                    std::lerp(1., std::sqrt(scattered * t), horizon);
                rgb[3 * (row * width + col) + c] = float(
                    0.04 * sky + 0.004 * t + night[c] + 760 * disc * std::min(power * t, 80.));
            }
        }
    }
    return Environment::FromEquirectangular({width, height}, rgb, Environment::Resolution::MIPMAPPED_SKY);
}

}  // namespace XOS::Nerion::test

#endif  // NERION_TESTS_THREE_CLEAR_SKY_H
