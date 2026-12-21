/**
 * @file layer.cc
 * @brief Combine diffuse and emissive layers using a shared varying mask.
 */

#include "layer.h"
#include "../../core/parallel-work.h"
#include "../../scene/image-sampler.h"

#include <glm/common.hpp>
#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <cmath>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Recover the base color or emitted radiance multiplier.
 * @param surface Surface being reduced.
 * @param emission Select radiance instead of diffuse reflectance.
 * @return Linear RGB, including any emission strength.
 */
glm::vec3 Tint(const MeshStandardMaterial& surface, bool emission) noexcept {
    const auto color = emission ? surface.emissive_ : surface.color_;
    return glm::vec3{color.r_, color.g_, color.b_} * (emission ? surface.emissive_intensity_ : 1.f);
}

/**
 * @brief Sample one layer in the same primary UV set as the blend mask.
 * @param layer Input material.
 * @param uv Texture center.
 * @param emission Whether to sample emission.
 * @return RGB texel including the material multiplier.
 */
glm::vec3 SampleLayer(const MeshStandardMaterial& layer, glm::vec2 uv, bool emission) noexcept {
    const auto& map        = emission ? layer.emissive_map_ : layer.map_;
    const auto  multiplier = Tint(layer, emission);
    return map ? multiplier * glm::vec3{SampleMaterialTexture(*map, uv)} : multiplier;
}

/**
 * @brief Bake a bounded RGB mixture with an independent scale for each HDR channel.
 * @param a First material.
 * @param b Second material.
 * @param mask Red channel of the shared factor texture.
 * @param emission Select radiance or reflectance.
 * @param gain Returned scale applied to the normalized texture.
 * @return Empty when both layers have zero energy in the selected channel group.
 * @throws std::domain_error For invalid energy values.
 */
std::shared_ptr<const Texture> BlendMap(
    const MeshStandardMaterial& a,
    const MeshStandardMaterial& b,
    const Texture&              mask,
    bool                        emission,
    Color&                      gain) {
    const auto peak = glm::max(Tint(a, emission), Tint(b, emission));
    if (!std::isfinite(peak.r) || !std::isfinite(peak.g) || !std::isfinite(peak.b)) {
        throw std::domain_error("nonfinite layer weight");
    }
    gain = {peak.r, peak.g, peak.b, 1};
    if (peak == glm::vec3{0}) {
        return {};
    }
    const auto& source         = mask.GetImage();
    const auto [width, height] = source.size_;
    const auto divisor         = glm::max(peak, glm::vec3{1e-20f});
    /*
     * A spectral map can exceed its uniform tint multiplier. Keep those
     * layers in linear half precision until lighting has consumed the mix.
     */
    const auto hdrLayer = [emission](const auto& layer) {
        const auto& map = emission ? layer.emissive_map_ : layer.map_;
        return map && map->IsRgba16f();
    };
    const bool                 hdr   = hdrLayer(a) || hdrLayer(b);
    const auto                 count = source.pixels_.size();
    Image                      image{source.size_, std::vector<std::uint8_t>(hdr ? 0 : count, 255)};
    std::vector<std::uint16_t> linear(hdr ? count : 0, glm::packHalf1x16(1.f));
    ParallelForRanges(0, height, 8, [&](int first, int last) {
        for (int y = first; y < last; ++y) {
            for (int x = 0; x < width; ++x) {
                const auto      offset = 4 * (y * width + x);
                const float     factor = source.pixels_[offset] / 255.f;
                const glm::vec2 uv{(x + 0.5f) / width, (y + 0.5f) / height};
                const auto      value =
                    glm::mix(SampleLayer(a, uv, emission), SampleLayer(b, uv, emission), factor);
                if (hdr) {
                    for (int i = 0; i < 3; ++i) {
                        linear[offset + i] =
                            glm::packHalf1x16(std::clamp(value[i] / divisor[i], -65504.f, 65504.f));
                    }
                    continue;
                }
                const auto bytes = glm::clamp(value / divisor, 0.f, 1.f) * 255.f + 0.5f;
                for (int i = 0; i < 3; ++i) {
                    image.pixels_[offset + i] = static_cast<std::uint8_t>(bytes[i]);
                }
            }
        }
    });
    if (hdr) {
        return Texture::FromRgba16f(source.size_, std::move(linear), mask.Sampling());
    }
    return std::make_shared<Texture>(std::move(image), TextureColorSpace::LINEAR, mask.Sampling());
}

}

/**
 * @brief Factor a shared diffuse response and mix the two color fields independently.
 * @param inputs Pair of surface closures.
 * @param mask Baked blend factor.
 * @return Compatible layered surface with no dependence on the compiler's storage.
 * @throws std::domain_error For different scattering lobes, normals or roughness.
 */
MeshStandardMaterial MixLayers(const Inputs& inputs, const Texture& mask) {
    const auto& a       = inputs.Surface("first");
    const auto& b       = inputs.Surface("second");
    const auto  diffuse = [](const MeshStandardMaterial& surface) {
        const auto sheen = surface.sheen_color_;
        return surface.specular_intensity_ == 0 && surface.metalness_ == 0 &&
               surface.transmission_ == 0 && surface.clearcoat_ == 0 && !surface.normal_map_ &&
               surface.opacity_ == 1 && sheen.r_ == 0 && sheen.g_ == 0 && sheen.b_ == 0;
    };
    if (!diffuse(a) || !diffuse(b) || a.diffuse_roughness_ != b.diffuse_roughness_) {
        throw std::domain_error("incompatible varying BSDF layers");
    }
    auto result                = a;
    result.map_                = BlendMap(a, b, mask, false, result.color_);
    result.emissive_map_       = BlendMap(a, b, mask, true, result.emissive_);
    result.emissive_intensity_ = 1;
    return result;
}

}
