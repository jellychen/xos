/**
 * @file specular-integration.cc
 * @brief Integrates the GGX directional albedo with a low-discrepancy sample sequence.
 */

#include "specular-integration.h"
#include "forward-ggx.h"
#include "../../core/parallel-work.h"

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Resolution along perceptual roughness and cosine of the view angle.
 */
constexpr int resolution = 16;
/**
 * @brief Number of GGX half-vector samples taken for each view and roughness.
 */
constexpr int sampleCount = 4096;

/**
 * @brief Integrate two Fresnel coefficients with the correlated Smith visibility term.
 * @param roughness Perceptual roughness at the center of this texel.
 * @param cosineView Cosine of the view angle at the center of this texel.
 * @param azimuth Unit-circle directions for the stratified azimuth samples.
 * @return Coefficients used to recover directional albedo from a material's Fresnel value.
 */
glm::vec2
Integrate(float roughness, float cosineView, const std::array<glm::vec2, sampleCount>& azimuth) {
    // Square perceptual roughness to get the microfacet distribution's alpha.
    const float     alpha2 = roughness * roughness * roughness * roughness;
    const glm::vec3 view{std::sqrt(1 - cosineView * cosineView), 0, cosineView};
    glm::vec2       integral{0};
    unsigned        reversed = 0;
    for (unsigned sample = 0; sample < sampleCount; ++sample) {
        // Reverse the low 12 bits of the index to stratify the polar samples.
        const float xi = static_cast<float>(reversed) / sampleCount;
        for (unsigned bit = sampleCount / 2; bit > 0; bit >>= 1) {
            reversed ^= bit;
            if (reversed & bit) {
                break;
            }
        }
        const float     cosineHalf = std::sqrt((1 - xi) / (1 + (alpha2 - 1) * xi));
        const float     sineHalf   = std::sqrt(std::max(0.0f, 1 - cosineHalf * cosineHalf));
        const glm::vec3 halfway{azimuth[sample] * sineHalf, cosineHalf};
        const float     viewHalf    = std::max(0.0f, glm::dot(view, halfway));
        const float     cosineLight = 2 * viewHalf * cosineHalf - cosineView;
        if (cosineLight <= 0) {
            continue;
        }
        const float viewMask =
            cosineLight * std::sqrt(alpha2 + (1 - alpha2) * cosineView * cosineView);
        const float lightMask =
            cosineView * std::sqrt(alpha2 + (1 - alpha2) * cosineLight * cosineLight);
        const float weight  = 2 * cosineLight * viewHalf / ((viewMask + lightMask) * cosineHalf);
        const float grazing = 1 - viewHalf;
        const float fresnel = grazing * grazing * grazing * grazing * grazing;
        integral += glm::vec2{1 - fresnel, fresnel} * weight;
    }
    return integral / static_cast<float>(sampleCount);
}

/**
 * @brief Create a linearly filterable RGBA8 texture with a high- and low-digit pair per
 * coefficient.
 * @return Owned BRDF integration lookup texture.
 */
std::shared_ptr<const Texture> MakeIntegrationTexture() {
    // Trigonometry for the uniform azimuth is shared across texels.
    std::array<glm::vec2, sampleCount> azimuth;
    for (int sample = 0; sample < sampleCount; ++sample) {
        const float angle = 2 * std::numbers::pi_v<float> * sample / sampleCount;
        azimuth[sample]   = {std::cos(angle), std::sin(angle)};
    }
    // Each worker writes distinct output rows.
    Image image{
        {resolution, resolution},
        std::vector<std::uint8_t>(resolution * resolution * 4)
    };
    ParallelFor(0, resolution, [&](int y) {
        for (int x = 0; x < resolution; ++x) {
            const auto result =
                Integrate((x + 0.5f) / resolution, (y + 0.5f) / resolution, azimuth);
            const auto offset = static_cast<std::size_t>(y * resolution + x) * 4;
            // Base 255 keeps coefficient reconstruction linear after hardware interpolation.
            for (int coefficient = 0; coefficient < 2; ++coefficient) {
                const auto code =
                    std::lround(65025.0f * std::clamp(result[coefficient], 0.0f, 1.0f));
                image.pixels_[offset + 2 * coefficient]     = static_cast<std::uint8_t>(code / 255);
                image.pixels_[offset + 2 * coefficient + 1] = static_cast<std::uint8_t>(code % 255);
            }
        }
    });
    return std::make_shared<const Texture>(std::move(image));
}

}  // namespace

/**
 * @brief Integrate the Fresnel scale and bias over the GGX lobe on first use.
 * @return Linear texture sampled at {roughness, dot(normal, view)}.
 */
const std::shared_ptr<const Texture>& SpecularIntegration() {
    // The CPU texture is immutable and reused when multiple devices render lit materials.
    static const auto integration = MakeIntegrationTexture();
    return integration;
}

/**
 * @brief Pack the Fresnel scale and bias texels independently of host byte order.
 * @return Process-lifetime data for 960 four-component unsigned uniform vectors.
 */
const std::array<std::uint32_t, 3840>& SpecularIntegrationWords() {
    static const auto words = [] {
        const auto&                     pixels = SpecularIntegration()->GetImage().pixels_;
        std::array<std::uint32_t, 3840> result{};
        for (std::size_t index = 0; index < resolution * resolution; ++index) {
            const auto offset = 4 * index;
            // In the shader the low byte always holds the scale's high base-255 digit.
            result[index] = std::uint32_t(pixels[offset]) |
                            (std::uint32_t(pixels[offset + 1]) << 8) |
                            (std::uint32_t(pixels[offset + 2]) << 16) |
                            (std::uint32_t(pixels[offset + 3]) << 24);
        }

        /*
         * Keep the original texture fallback at word zero. Each adapter also
         * reads the graph coefficients from the same immutable uniform block.
         */
        std::ranges::copy(ForwardGgx(), result.begin() + resolution * resolution);
        return result;
    }();
    return words;
}

}  // namespace XOS::Nerion::Detail
