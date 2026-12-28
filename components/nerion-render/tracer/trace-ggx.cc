/**
 * @file trace-ggx.cc
 * @brief Integrate the graph's distinct GGX lobes into a local scattering frame.
 */

#include "trace-ggx.h"
#include "ggx-energy-data.h"
#include "trace-anisotropy.h"
#include "trace-surface.h"

#include <glm/common.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Grid origins in float elements. Each glass grid has an independent average plane.
 */
constexpr unsigned kReflection = 0, kAverage = 1024, kEnter = 1056, kEnterAverage = 5152,
                   kDielectric = 5408, kExit = 9504, kExitAverage = 13600;
static_assert(kExitAverage + 256 == kGgxEnergyData.size());

/**
 * @brief Expand normalized samples once for all CPU workers and device uploads.
 */
constexpr auto kEnergy = [] {
    /*
     * The precomputed grid uses UNORM16. Expand it at compile time so lookup
     * cost is independent of the scalar representation of the generated data.
     */
    std::array<float, kGgxEnergyData.size()> data{};
    for (std::size_t i = 0; i < data.size(); ++i) {
        data[i] = float(kGgxEnergyData[i]) / 65535.f;
    }
    return data;
}();

/**
 * @brief Linearly interpolate samples on a regular grid that includes both endpoints.
 * @tparam Side Number of samples per axis.
 * @param offset First sample along the selected axis.
 * @param x Normalized interpolation coordinate.
 * @param stride Distance between consecutive samples, measured in floats.
 * @param sample Function reading a sample or interpolating the remaining dimensions.
 * @return Value at x with coordinates clamped to the grid.
 */
template <unsigned Side, typename Sample>
float Interpolate(unsigned offset, float x, unsigned stride, const Sample& sample) noexcept {
    /*
     * Keep the upper neighbor valid at the final endpoint.
     */
    const float p     = std::clamp(x, 0.f, 1.f) * (Side - 1);
    const auto  left  = std::min(static_cast<unsigned>(p), Side - 2);
    const auto  index = offset + stride * left;
    return glm::mix(sample(index), sample(index + stride), p - left);
}

/**
 * @brief Evaluate a row interpolated across roughness.
 * @tparam Side Number of samples per row.
 * @param offset First value in the row.
 * @param r Perceptual roughness in [0, 1].
 * @return Interpolated albedo or Fresnel factor.
 */
template <unsigned Side>
float Row(unsigned offset, float r) noexcept {
    return Interpolate<Side>(offset, r, 1, [](unsigned i) { return kEnergy[i]; });
}

/**
 * @brief Bilinear interpolation across a grid slice.
 * @tparam Side Number of samples along either axis.
 * @param offset First value in the slice.
 * @param r Perceptual roughness.
 * @param y View cosine or optical coordinate.
 * @return Interpolated scalar.
 */
template <unsigned Side>
float Plane(unsigned offset, float r, float y) noexcept {
    return Interpolate<Side>(offset, y, Side, [r](unsigned i) { return Row<Side>(i, r); });
}

/**
 * @brief Trilinear lookup for refractive energy or dielectric directional Fresnel.
 * @param offset First sample in the volume.
 * @param r Perceptual roughness.
 * @param mu View cosine.
 * @param z Fourth root of normal-incidence reflectance.
 * @return Interpolated scalar.
 */
float Volume(unsigned offset, float r, float mu, float z) noexcept {
    return Interpolate<16>(offset, z, 256, [r, mu](unsigned i) { return Plane<16>(i, r, mu); });
}

/**
 * @brief Sum the Kulla-Conty interreflection series after the first bounce.
 * @param reflectance Mean Fresnel or constant tint of each internal event.
 * @param directional Single-scattering albedo toward the viewer.
 * @param average Cosine-weighted hemispherical albedo.
 * @return Multiplier of the first scattering event.
 */
glm::vec3 Recover(glm::vec3 reflectance, float directional, float average) noexcept {
    /*
     * Restrict the mean to physical reflectance. The first bounce already
     * includes its own tint, so only the higher orders need a correction.
     */
    const auto f        = glm::clamp(reflectance, 0.f, 1.f);
    const auto returned = (f * average) / (1.f - f * (1.f - average));
    return 1.f + (1.f / std::max(1.e-6f, directional) - 1.f) * returned;
}

}  // namespace

/**
 * @brief Access the same coefficients used by the host integrator.
 * @return Read-only program-lifetime data in device order.
 */
std::span<const float> TraceGgxEnergy() noexcept {
    return kEnergy;
}

/**
 * @brief Prepare distinct diffuse, metallic and dielectric responses at one vertex.
 * @param surface Hit-local sampled material.
 * @param cosine Incident view cosine in the oriented surface frame.
 * @param tint Metallic grazing tint at cosine 1/7.
 * @param intensity Dielectric specular level relative to the authored IOR.
 * @param multiple Enable energy recovery for indirect microfacet interactions.
 */
void PrepareTraceGgx(
    TraceSurface& surface,
    float         cosine,
    glm::vec3     tint,
    float         intensity,
    bool          multiple) noexcept {
    /*
     * Both the incident cosine and optical coordinates include grid endpoints.
     */
    const auto model = surface.microfacet_;
    float      r     = surface.roughness_;
    if (surface.anisotropy_ > 0.f) {
        /*
         * The lookup tables use perceptual roughness. Once either GGX
         * width saturates, their product no longer equals r to the fourth.
         */
        const auto [ax, ay] = GgxWidths(r, surface.anisotropy_);
        r                   = std::sqrt(std::sqrt(ax * ay));
    }
    const float mu         = std::clamp(cosine, 0.f, 1.f);
    const bool  mixedGlass = model == MicrofacetModel::PRINCIPLED && surface.transmission_ > 0.f &&
                            !surface.thin_walled_;
    if (IsGlass(model) || mixedGlass) {
        /*
         * A ray leaving the medium can encounter total internal reflection.
         * Each interface orientation therefore has its own integrated data.
         */
        const float amplitude = (surface.ior_ - 1.f) / (surface.ior_ + 1.f);
        if (mixedGlass) {
            surface.glass_f0_ = glm::clamp(tint * (amplitude * amplitude), 0.f, 1.f);
        }
        if (multiple && (model == MicrofacetModel::GLASS || mixedGlass)) {
            const float z        = std::sqrt(std::abs(amplitude));
            const bool  entering = surface.front_ == (surface.ior_ >= 1.f);
            const float width    = mixedGlass ? surface.roughness_ : r;
            const float e        = Volume(entering ? kEnter : kExit, width, mu, z);
            const float average  = Plane<16>(entering ? kEnterAverage : kExitAverage, width, z);
            if (mixedGlass) {
                surface.glass_scale_ =
                    Recover(glm::sqrt(glm::clamp(surface.color_, 0.f, 1.f)), e, average);
            } else {
                surface.gloss_scale_ = Recover(surface.color_, e, average);
            }
        }
        if (!mixedGlass) {
            return;
        }
    }

    if (IsRefraction(model) || model == MicrofacetModel::DIFFUSE ||
        model == MicrofacetModel::TRANSLUCENT ||
        (model == MicrofacetModel::STANDARD && surface.metalness_ == 0)) {
        return;
    }

    /*
     * A constant-colored glossy reflector has no grazing-angle Fresnel rise.
     */
    const float e       = multiple ? Plane<32>(kReflection, r, mu) : 1.f;
    const float average = multiple ? Row<32>(kAverage, r) : 1.f;
    if (surface.conductor_) {
        surface.gloss_scale_ = Recover(surface.conductor_->average_, e, average);
        return;
    }
    if (model == MicrofacetModel::GLOSSY) {
        surface.gloss_scale_ = Recover(surface.color_, e, average);
        return;
    }

    /*
     * Fit F82 at cos(theta)=1/7. Its cosine-weighted integral contributes -B/126.
     */
    if (surface.metalness_ > 0) {
        const auto color = glm::clamp(surface.color_, 0.f, 1.f);
        if (model == MicrofacetModel::PRINCIPLED) {
            constexpr float kEdge  = 6.f / 7.f;
            constexpr float kFifth = kEdge * kEdge * kEdge * kEdge * kEdge;
            surface.f82_           = (color + (1.f - color) * kFifth) * (7.f / (kFifth * kEdge)) *
                           (1.f - glm::clamp(tint, 0.f, 1.f));
        }
        const auto mean = color + (1.f - color) / 21.f - surface.f82_ / 126.f;
        const auto gain = Recover(mean, e, average);
        surface.gloss_scale_ =
            model == MicrofacetModel::STANDARD ? 1.f + surface.metalness_ * (gain - 1.f) : gain;
    }
    if (model != MicrofacetModel::PRINCIPLED || surface.metalness_ >= 1) {
        return;
    }

    /*
     * Adjust dielectric IOR through normal-incidence power, leaving tint independent.
     */
    const float amplitude = (surface.ior_ - 1) / (surface.ior_ + 1);
    const float f0        = std::clamp(amplitude * amplitude * intensity, 0.f, 0.99f);
    const float root      = std::sqrt(f0);
    const float eta       = (1.f + root) / (1.f - root);
    surface.specular_ior_ = eta;
    if (f0 == 0) {
        return;
    }

    /*
     * The average dielectric Fresnel fit is over the projected hemisphere.
     * Subtract the reflected layer's maximum channel from the available diffuse weight.
     */
    const float mean     = (eta - 1.f) / (4.08567f + 1.00071f * eta);
    const float fraction = std::clamp((mean - f0) / (1.f - f0), 0.f, 1.f);
    surface.dielectric_scale_ =
        Recover(surface.specular_ + (1.f - surface.specular_) * fraction, e, average);

    /*
     * Remaining diffuse energy depends on the entire projected lobe,
     * including its single-scatter loss, not on one sampled half vector.
     */
    const float factor = Volume(kDielectric, r, mu, std::sqrt(root));
    const auto  albedo =
        (surface.specular_ + (1.f - surface.specular_) * factor) * surface.dielectric_scale_ * e;
    surface.diffuse_weight_ = std::max(0.f, 1.f - std::max({albedo.r, albedo.g, albedo.b}));
}

}  // namespace XOS::Nerion::Detail
