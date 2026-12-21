/**
 * @file material-data-cache.cc
 * @brief Retains exact source extents and builds isolated mip chains for packed data maps.
 */

#include "material-data-cache.h"
#include "../core/parallel-work.h"

#include <cmath>
#include <cstring>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Decode one source-channel sample before generating a mip of an sRGB source.
 * @param value Encoded channel byte.
 * @return Linear channel intensity from zero to one.
 */
float Decode(std::uint8_t value) {
    const float encoded = value / 255.0f;
    return encoded <= 0.04045f ? encoded / 12.92f : std::pow((encoded + 0.055f) / 1.055f, 2.4f);
}

/**
 * @brief Preserve the source transfer function when storing a generated mip texel.
 * @param value Linear intensity from zero to one.
 * @return Encoded channel byte.
 */
std::uint8_t Encode(float value) {
    const float encoded =
        value <= 0.0031308f ? 12.92f * value : 1.055f * std::pow(value, 1.0f / 2.4f) - 0.055f;
    return std::uint8_t(std::lround(255.0f * encoded));
}

/**
 * @brief Filter one mip into the following level without touching any other source's texels.
 * @param input RGBA8 texels of the previous level.
 * @param src Extent of the previous level.
 * @param output Destination texels in the combined image.
 * @param dst Extent of the destination level.
 * @param srgb Decode and re-encode RGB for application-supplied sRGB textures.
 */
void Downsample(
    const std::uint8_t* input,
    PixelSize           src,
    std::uint8_t*       output,
    PixelSize           dst,
    bool                srgb) {
    const auto writeRow = [&](int row) {
        const float y  = (row + 0.5f) * src.height_ / dst.height_ - 0.5f;
        const int   y0 = int(y);
        const int   y1 = std::min(y0 + 1, src.height_ - 1);
        for (int column = 0; column < dst.width_; ++column) {
            // Sample the new texel center in the previous level, including odd extents.
            const float x  = (column + 0.5f) * src.width_ / dst.width_ - 0.5f;
            const int   x0 = int(x);
            const int   x1 = std::min(x0 + 1, src.width_ - 1);
            const auto  at = [&](int ix, int iy, int channel) {
                const auto byte = input[4 * (std::size_t(iy) * src.width_ + ix) + channel];
                return srgb && channel < 3 ? Decode(byte) : byte / 255.0f;
            };
            for (int channel = 0; channel < 4; ++channel) {
                const float top    = std::lerp(at(x0, y0, channel), at(x1, y0, channel), x - x0);
                const float bottom = std::lerp(at(x0, y1, channel), at(x1, y1, channel), x - x0);
                const float value  = std::lerp(top, bottom, y - y0);
                output[4 * (std::size_t(row) * dst.width_ + column) + channel] =
                    srgb && channel < 3 ? Encode(value) : std::uint8_t(std::lround(255.0f * value));
            }
        }
    };
    if (std::size_t(dst.width_) * dst.height_ >= 16384) {
        ParallelFor(0, dst.height_, writeRow);
    } else {
        for (int row = 0; row < dst.height_; ++row) {
            writeRow(row);
        }
    }
}

/**
 * @brief Build the immutable raw data texture used by the backend-independent layout.
 * @param layout Packed source extents and offsets.
 * @return Linear texture with shader-controlled filtering and individually stored mip levels.
 */
std::shared_ptr<const Texture> MakeAtlas(const MaterialDataLayout& layout) {
    const auto size = layout.Extent();
    Image      atlas{size, std::vector<std::uint8_t>(4 * std::size_t(size.width_) * size.height_)};
    for (unsigned slot = 0; slot < MaterialDataLayout::COUNT; ++slot) {
        const auto* owner = layout.Source(slot);
        if (!owner) {
            continue;
        }
        const auto offset = layout.Offset(slot);
        bool       copied = false;
        for (unsigned previous = 0; previous < slot; ++previous) {
            copied |= layout.Source(previous) && layout.Offset(previous) == offset;
        }
        if (copied) {
            continue;
        }

        // Flatten rows without padding, preserving all base texels exactly.
        const auto& source = (*owner)->GetImage();
        auto*       input  = atlas.pixels_.data() + 4 * offset;
        std::memcpy(input, source.pixels_.data(), source.pixels_.size());
        if ((*owner)->Sampling().mipmap_ != TextureSampling::Mipmap::NONE) {
            auto       mip  = source.size_;
            const bool srgb = (*owner)->ColorSpace() == TextureColorSpace::SRGB;
            while (mip.width_ > 1 || mip.height_ > 1) {
                const PixelSize next{std::max(1, mip.width_ / 2), std::max(1, mip.height_ / 2)};
                auto*           output = input + 4 * std::size_t(mip.width_) * mip.height_;
                Downsample(input, mip, output, next, srgb);
                input = output;
                mip   = next;
            }
        }
    }
    TextureSampling nearest;
    nearest.magnification_ = nearest.minification_ = TextureSampling::Filter::NEAREST;
    return std::make_shared<const Texture>(std::move(atlas), TextureColorSpace::LINEAR, nearest);
}

}  // namespace

/**
 * @brief Return the existing combined image or create one for this source combination.
 */
const std::shared_ptr<const Texture>& MaterialDataCache::Get(const MaterialDataLayout& layout) {
    if (const auto* direct = layout.Direct()) {
        return *direct;
    }
    if (layout.Extent().width_ == 0) {
        static const std::shared_ptr<const Texture> empty;
        return empty;
    }
    Key key;
    for (unsigned slot = 0; slot < MaterialDataLayout::COUNT; ++slot) {
        if (const auto* texture = layout.Source(slot)) {
            key[slot] = *texture;
        }
    }
    const auto found = atlases_.find(key);
    if (found != atlases_.end()) {
        return found->second;
    }
    // Complete construction before inserting so a failed allocation can be retried.
    return atlases_.emplace(std::move(key), MakeAtlas(layout)).first->second;
}

/**
 * @brief Drop cache entries after any nonempty source loses its last owner.
 */
void MaterialDataCache::Collect() {
    const std::weak_ptr<const Texture> empty;
    std::erase_if(atlases_, [&](const auto& entry) {
        return std::ranges::any_of(entry.first, [&](const auto& source) {
            return source.expired() && (source.owner_before(empty) || empty.owner_before(source));
        });
    });
}

}  // namespace XOS::Nerion::Detail
