/**
 * @file material-data-layout.cc
 * @brief Aligns shared extension data without resizing authored maps.
 */

#include "material-data-layout.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <stdexcept>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Count a source's texels, including the mip chain requested by its sampler.
 * @param source Original linear data texture.
 * @return Number of contiguous atlas texels occupied by the source.
 */
std::size_t TexelCount(const Texture& source) {
    const auto size   = source.GetImage().size_;
    auto       width  = std::size_t(size.width_);
    auto       height = std::size_t(size.height_);
    auto       count  = width * height;
    if (source.Sampling().mipmap_ != TextureSampling::Mipmap::NONE) {
        // Mip dimensions halve by truncation and each axis retains at least one texel.
        while (width > 1 || height > 1) {
            width  = std::max(width / 2, std::size_t{1});
            height = std::max(height / 2, std::size_t{1});
            count += width * height;
        }
    }
    return count;
}

/**
 * @brief Encode the independent address and filter modes for the optional packed sampler.
 * @param source Immutable source image and sampler description.
 * @return Bits for U/V wrapping, magnification and minification filters, and mip selection.
 */
unsigned SamplerBits(const Texture& source) {
    const auto& sampling = source.Sampling();
    return unsigned(sampling.wrap_u_) | (unsigned(sampling.wrap_v_) << 2) |
           (unsigned(sampling.magnification_) << 4) | (unsigned(sampling.minification_) << 5) |
           (unsigned(sampling.mipmap_) << 6) |
           (unsigned(source.ColorSpace() == TextureColorSpace::SRGB) << 8);
}

}  // namespace

/**
 * @brief Decide if the active roles can use one ordinary hardware sampler or need packed data.
 * @param material PBR settings borrowed while the layout is in use.
 */
MaterialDataLayout::MaterialDataLayout(const MeshStandardParameters* material) {
    rows_[COUNT].x = -1;
    if (!material) {
        return;
    }

    film_enabled_  = UsesFilm(*material);
    sheen_enabled_ = UsesSheen(*material);
    const std::array maps{
        material->ForwardAnisotropy() > 0 ? &material->anisotropy_map_ : nullptr,
        film_enabled_ ? &material->iridescence_map_ : nullptr,
        film_enabled_ ? &material->iridescence_thickness_map_ : nullptr,
        sheen_enabled_ ? &material->sheen_color_map_ : nullptr,
        sheen_enabled_ ? &material->sheen_roughness_map_ : nullptr,
        material->diffuse_roughness_ > 0 ? &material->diffuse_roughness_map_ : nullptr,
        &material->alpha_map_,
    };
    unsigned unique = 0;
    for (unsigned slot = 0; slot < COUNT; ++slot) {
        if (maps[slot] && *maps[slot]) {
            sources_[slot]      = &Texture::ImageSource(*maps[slot]);
            const auto& texture = **sources_[slot];
            const auto  size    = texture.GetImage().size_;
            rows_[slot]         = {0, 0, float(size.width_), float(size.height_)};
            rows_[COUNT + (slot + 1) / 4][(slot + 1) % 4] = float(SamplerBits(texture));
            if (unique == 0) {
                direct_ = sources_[slot];
                unique  = 1;
            } else if (sources_[slot]->get() != direct_->get()) {
                unique = 2;
            }
        }
    }
    if (unique <= 1) {
        rows_[COUNT].x = direct_ ? 0 : -1;
        return;
    }
    direct_ = nullptr;

    // Keep indices in the shader's signed integer range, with room for interpolation taps.
    constexpr std::size_t maximumTexels = std::size_t{1} << 30;
    std::size_t           total         = 0;
    for (unsigned slot = 0; slot < COUNT; ++slot) {
        if (!sources_[slot]) {
            continue;
        }
        unsigned previous = 0;
        for (; previous < slot; ++previous) {
            if (sources_[previous] && *sources_[previous] == *sources_[slot]) {
                break;
            }
        }
        if (previous < slot) {
            // Several texture views can sample the same packed source at different UVs.
            offsets_[slot] = offsets_[previous];
            continue;
        }
        // The combined extension texture stores byte maps. A lone floating-point map can still
        // use the device sampler directly, without going through this packed representation.
        if ((*sources_[slot])->IsRgba16f()) {
            throw std::invalid_argument("Combined PBR data maps require RGBA8 source images");
        }
        const auto size = TexelCount(**sources_[slot]);
        if (size > maximumTexels - total) {
            throw std::length_error("Combined PBR data maps exceed the atlas address range");
        }
        offsets_[slot] = total;
        total += size;
    }
    const auto width = std::bit_ceil(std::max(2u, unsigned(std::ceil(std::sqrt(double(total))))));
    extent_          = {int(width), int((total + width - 1) / width)};
    rows_[COUNT].x   = float(std::countr_zero(width));
    for (unsigned slot = 0; slot < COUNT; ++slot) {
        if (sources_[slot]) {
            rows_[slot].x = float(offsets_[slot] % width);
            rows_[slot].y = float(offsets_[slot] / width);
        }
    }
}

/**
 * @brief Check both endpoints if a thickness map can address the full authored range.
 * @param material Standard parameters of the current surface.
 * @return True when the film can reflect energy at nonzero thickness.
 */
bool MaterialDataLayout::UsesFilm(const MeshStandardParameters& material) noexcept {
    /*
     * glTF permits decreasing thickness ranges. A zero upper endpoint can therefore
     * still contribute when the texture selects the lower endpoint.
     */
    return material.iridescence_ > 0 &&
           (material.iridescence_thickness_max_ > 0 ||
            (material.iridescence_thickness_map_ && material.iridescence_thickness_min_ > 0));
}

/**
 * @brief Exclude textures retained by materials with an inactive fiber layer.
 * @param material Standard parameters of the current surface.
 * @return True if at least one channel of the sheen color is positive.
 */
bool MaterialDataLayout::UsesSheen(const MeshStandardParameters& material) noexcept {
    const auto sheen = material.sheen_color_;
    return std::max({sheen.r_, sheen.g_, sheen.b_}) > 0;
}

}  // namespace XOS::Nerion::Detail
