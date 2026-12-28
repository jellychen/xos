/**
 * @file finish-material.cc
 * @brief Compile native PBR channels and reuse textures across preview frames.
 */
#include "finish-material.h"
#include "components/nerion/scene/texture.h"
#include <cmath>
#include <numbers>

namespace XOS::Sr3d::Detail {
namespace {
using C                  = Channel;
using Map                = std::shared_ptr<const Nerion::Texture>;
constexpr float kRadians = std::numbers::pi_v<float> / 180.f;

/** @brief Convert packed sRGB into linear reflectance before shading. */
Nerion::Color Reflectance(int rgb) {
    const auto linear = [](int v) {
        const float c = (v & 255) / 255.f;
        return c <= .04045f ? c / 12.92f : std::pow((c + .055f) / 1.055f, 2.4f);
    };
    return {linear(rgb >> 16), linear(rgb >> 8), linear(rgb), 1};
}

/** @brief Deterministic, tileable height fields for the built-in surface library. */
int Height(int kind, unsigned x, unsigned y) {
    x %= 128;
    y %= 128;
    unsigned seed    = (y * 128 + x) * 2654435761u;
    seed             = (seed ^ (seed >> 16)) * 2246822519u;
    const auto grain = int((seed >> 16) & 63);
    if (kind == 2) {
        return 182 + int(40 * std::sin(y * 2.159845)) + grain / 2;
    }
    if (kind == 3) {
        return 140 + (((x / 8 + y / 8) % 2) ? x : y) % 8 * 13;
    }
    return 152 + grain;
}

/** @brief Sample a mask from either an imported bitmap or a bundled procedural field. */
uint8_t Mask(const FinishMap& map, int x, int y, int w, int h) {
    if (map.image_) {
        const auto& image = *map.image_;
        return image.rgba_[4 * ((y * image.height_ / h) * image.width_ + x * image.width_ / w)];
    }
    return map.kind_ ? Height(map.kind_, x, y) : 255;
}

/** @brief Pack the two independent metal and roughness masks into Nerion B and G. */
Map Bitmap(C key, const FinishMap& a, const FinishMap& b) {
    if (!a.kind_ && !b.kind_) {
        return {};
    }
    const int     w = std::max(a.image_ ? a.image_->width_ : 1, b.image_ ? b.image_->width_ : 1);
    const int     h = std::max(a.image_ ? a.image_->height_ : 1, b.image_ ? b.image_->height_ : 1);
    const int     width  = a.image_ || b.image_ ? w : 128;
    const int     height = a.image_ || b.image_ ? h : 128;
    Nerion::Image image{
        {width, height},
        {}
    };
    if (a.image_ && (key == C::COLOR || key == C::EMISSION || key == C::NORMAL)) {
        image.pixels_ = a.image_->rgba_;
    } else {
        image.pixels_.resize(width * height * 4, 255);
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                auto*      pixel = image.pixels_.data() + 4 * (width * y + x);
                const auto value = Mask(a, x, y, width, height);
                if (key == C::NORMAL) {
                    pixel[0] = 128 + (Height(a.kind_, x - 1, y) - Height(a.kind_, x + 1, y)) / 2;
                    pixel[1] = 128 + (Height(a.kind_, x, y - 1) - Height(a.kind_, x, y + 1)) / 2;
                } else if (key == C::ROUGH) {
                    pixel[1] = value;
                    pixel[2] = Mask(b, x, y, width, height);
                } else if (key == C::ANISOTROPY) {
                    pixel[1] = 128;
                    pixel[2] = value;
                } else {
                    pixel[0] = pixel[1] = pixel[2] = value;
                }
            }
        }
    }
    Nerion::TextureSampling sampler;
    sampler.wrap_u_ = sampler.wrap_v_ = Nerion::TextureSampling::Wrap::REPEAT;
    return std::make_shared<const Nerion::Texture>(
        std::move(image),
        (key == C::COLOR || key == C::EMISSION) ? Nerion::TextureColorSpace::SRGB
                                                : Nerion::TextureColorSpace::LINEAR,
        sampler);
}
}

/** @brief A change in UV scale or angle creates a view, not a new pixel buffer. */
Map FinishMaterial::Texture(const Finish& finish, C key) {
    auto&      binding = textures_[int(key)];
    const auto first   = key == C::GRAIN ? FinishMap{1, {}} : finish.maps_[int(key)];
    const auto second  = key == C::ROUGH ? finish.maps_[int(C::METAL)] : FinishMap{};
    if (binding.first_ != first || binding.second_ != second) {
        binding = {first, second, Bitmap(key, first, second)};
    }
    if (!binding.pixels_) {
        return {};
    }
    const float                factor = key == C::GRAIN ? 4.f / finish.Number(C::GRAIN_SIZE) : 1.f;
    Nerion::TextureCoordinates coords;
    coords.scale_    = {finish.Number(C::SCALE_U) * factor, finish.Number(C::SCALE_V) * factor};
    coords.rotation_ = finish.Number(C::ROTATION) * kRadians;
    return Nerion::Texture::WithCoordinates(binding.pixels_, coords);
}

/**
 * @brief Resolve all enabled PBR lobes and texture bindings.
 * @param f Current preset and user adjustments.
 * @return A material with its original UV transforms.
 */
Nerion::MeshStandardMaterial FinishMaterial::Build(const Finish& f) {
    if (kind_ != f.kind_) {
        textures_ = {};
        kind_     = f.kind_;
    }
    Nerion::MeshStandardMaterial p;
    p.side_               = Nerion::MaterialSide::DOUBLE;
    p.color_              = Reflectance(f.Get(C::COLOR));
    p.emissive_intensity_ = f.Number(C::EMISSION_POWER);
    if (p.emissive_intensity_ > 0.f) {
        p.emissive_     = Reflectance(f.Get(C::EMISSION));
        p.emissive_map_ = Texture(f, C::EMISSION);
    }
    p.metalness_              = f.Number(C::METAL);
    p.roughness_              = f.Number(C::ROUGH);
    p.specular_intensity_     = f.Number(C::REFLECT);
    p.anisotropy_             = f.Number(C::ANISOTROPY);
    p.anisotropy_rotation_    = f.Number(C::DIRECTION) * kRadians;
    p.ior_                    = f.Number(C::IOR);
    p.normal_scale_           = {f.Number(C::NORMAL), f.Number(C::NORMAL)};
    p.ao_map_intensity_       = f.Number(C::AO);
    p.map_                    = Texture(f, C::COLOR);
    p.metallic_roughness_map_ = Texture(f, C::ROUGH);
    p.normal_map_             = Texture(f, C::NORMAL);
    p.ao_map_                 = Texture(f, C::AO);
    p.anisotropy_map_         = Texture(f, C::ANISOTROPY);
    if (f.Get(C::COATED) || f.kind_ == FinishKind::CERAMIC) {
        const bool ceramic         = f.kind_ == FinishKind::CERAMIC;
        const auto coat            = ceramic ? C::GLAZE : C::COAT;
        const auto rough           = ceramic ? C::GLAZE_ROUGH : C::COAT_ROUGH;
        p.clearcoat_               = f.Number(coat);
        p.clearcoat_roughness_     = f.Number(rough);
        p.clearcoat_map_           = Texture(f, coat);
        p.clearcoat_roughness_map_ = Texture(f, rough);
    }
    // Complete the same material for every preset. Nerion shares a single volume
    // between direct transmission and the diffuse approximation of scattering.
    const float transmit = f.Number(C::TRANSMISSION);
    const float scatter  = f.Number(C::SCATTER);
    const float porous   = f.Number(C::POROSITY);
    p.transmission_      = transmit + (1.f - transmit) * scatter * .32f;
    if (p.transmission_ > 0.f) {
        p.transmission_map_  = Texture(f, C::TRANSMISSION);
        p.thickness_         = f.Get(C::THIN) ? 0.f : 1.f;
        p.attenuation_color_ = p.color_;
        p.attenuation_distance_ =
            std::lerp(f.Number(C::ABSORPTION), f.Number(C::RADIUS), scatter / (scatter + transmit));
    }
    p.diffuse_roughness_ = scatter + (1.f - scatter) * porous;
    p.specular_intensity_ *= 1.f - .72f * porous;
    if (f.Get(C::GRAIN) && !p.normal_map_) {
        p.bump_map_   = Texture(f, C::GRAIN);
        p.bump_scale_ = f.Number(C::GRAIN) * f.Number(C::NORMAL) * .12f;
    }
    return p;
}
}
