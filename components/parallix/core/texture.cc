/**
 * @file texture.cc
 * @brief Validate image layouts and build box-filtered mip chains.
 */

#include "texture.h"

#include "binary16.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace XOS::Parallix {

namespace {

/**
 * @brief Read an unnormalized channel for the downsampling pass.
 * @param bits Original channel bits with zero high padding.
 * @param format Storage encoding.
 * @return Value in the original channel domain.
 */
double Decode(std::uint32_t bits, TextureFormat format) {
    switch (format) {
    case TextureFormat::F32: return std::bit_cast<float>(bits);
    case TextureFormat::F16: return Detail::DecodeHalf(bits);
    case TextureFormat::I32: return std::bit_cast<std::int32_t>(bits);
    case TextureFormat::I16: return std::bit_cast<std::int16_t>(std::uint16_t(bits));
    case TextureFormat::I8:  return std::bit_cast<std::int8_t>(std::uint8_t(bits));
    default:                 return bits;
    }
}

/**
 * @brief Round an average back into the underlying channel format.
 * @param value Box-filtered channel.
 * @param format Storage encoding.
 * @return Low bits of the packed channel.
 */
std::uint32_t Encode(double value, TextureFormat format) {
    if (format == TextureFormat::F32) {
        return std::bit_cast<std::uint32_t>(float(value));
    }
    if (format == TextureFormat::F16) {
        return Detail::EncodeHalf(value);
    }
    return std::uint32_t(std::int64_t(Detail::RoundEven(value)));
}

}  // namespace

/**
 * @brief Obtain the number of channels stored in one packed word.
 * @return One, two or four.
 * @throws std::invalid_argument For an unknown encoding.
 */
unsigned TextureLayout::ChannelsPerWord() const {
    switch (format_) {
    case TextureFormat::U8:
    case TextureFormat::I8:  return 4;
    case TextureFormat::F16:
    case TextureFormat::U16:
    case TextureFormat::I16: return 2;
    case TextureFormat::F32:
    case TextureFormat::U32:
    case TextureFormat::I32: return 1;
    default:                 throw std::invalid_argument("Unknown texture channel format");
    }
}

/**
 * @brief Calculate the channel offsets of the levels and the final end offset.
 * @return One offset per mip level followed by the total channel count.
 * @throws std::invalid_argument For invalid dimensions or excessive storage.
 */
std::vector<std::uint32_t> TextureLayout::LevelOffsets() const {
    if (shape_.empty() || shape_.size() > 3 ||
        (channels_ != 1 && channels_ != 2 && channels_ != 4)) {
        throw std::invalid_argument("Invalid texture rank or channel count");
    }
    for (const auto extent : shape_) {
        if (extent <= 0 || extent > (1 << 23)) {
            throw std::invalid_argument("Texture extent exceeds exact f32 texel addressing");
        }
    }
    const auto full  = unsigned(std::bit_width(unsigned(std::ranges::max(shape_))));
    const auto count = levels_ ? levels_ : full;
    if (count > full || count > 16) {
        throw std::invalid_argument("Texture mip chain too long");
    }
    std::vector<std::uint32_t> offsets{0};
    for (unsigned level = 0; level < count; ++level) {
        auto size = channels_;
        for (const auto extent : shape_) {
            const auto width = unsigned(std::max(1, extent >> level));
            if (size > (UINT32_MAX - offsets.back()) / width) {
                throw std::invalid_argument("Texture exceeds 32-bit channel addressing");
            }
            size *= width;
        }
        offsets.push_back(offsets.back() + size);
    }
    return offsets;
}

/**
 * @brief Resolve defaults and validate all levels before allocation or recording.
 * @return A checked layout with explicit filters, addresses and level count.
 * @throws std::invalid_argument For unsupported or unaddressable layouts.
 */
TextureLayout TextureLayout::Resolved() const {
    (void)ChannelsPerWord();
    auto result        = *this;
    result.levels_     = unsigned(LevelOffsets().size() - 1);
    const auto integer = format_ == TextureFormat::I32 || format_ == TextureFormat::U32;
    for (auto* filter : {&result.filter_, &result.mip_filter_}) {
        if (*filter == TextureFilter::DEFAULT) {
            *filter = integer ? TextureFilter::CLOSEST : TextureFilter::LINEAR;
        } else if (*filter != TextureFilter::CLOSEST && *filter != TextureFilter::LINEAR) {
            throw std::invalid_argument("Invalid texture filter");
        }
    }
    if (integer && (result.filter_ == TextureFilter::LINEAR ||
                    (result.levels_ > 1 && result.mip_filter_ == TextureFilter::LINEAR))) {
        throw std::invalid_argument("32-bit integer textures require closest filtering");
    }
    if (address_.size() <= 1) {
        result.address_.resize(
            shape_.size(), address_.empty() ? TextureAddress::CLAMP : address_[0]);
    } else if (address_.size() != shape_.size()) {
        throw std::invalid_argument("Texture address mode count mismatch");
    }
    for (const auto mode : result.address_) {
        if (mode < TextureAddress::CLAMP || mode > TextureAddress::BORDER) {
            throw std::invalid_argument("Unknown texture address mode");
        }
    }
    return result;
}

/**
 * @brief Pack a base image and generate its mip chain once at upload time.
 * @param layout Static image and sampler properties.
 * @param pixels Native channel bytes in depth, row, column, channel order.
 * @return Packed words ready for a read-only table binding.
 * @throws std::invalid_argument For an incorrect byte count or unsupported layout.
 */
std::vector<std::uint32_t> PackTexture(
    const TextureLayout&       layout,
    std::span<const std::byte> pixels) {
    const auto spec    = layout.Resolved();
    const auto offsets = spec.LevelOffsets();
    const auto pack    = spec.ChannelsPerWord();
    const auto width   = 32u / pack;
    const auto bytes   = width / 8;
    const auto mask    = UINT32_MAX >> (32 - width);
    if (pixels.size() != std::uint64_t(offsets[1]) * bytes) {
        throw std::invalid_argument("Texture base image size mismatch");
    }
    std::vector<std::uint32_t> words(1 + (offsets.back() - 1) / pack);
    const auto                 store = [&](std::uint32_t index, std::uint32_t bits) {
        words[index / pack] |= (bits & mask) << ((index % pack) * width);
    };
    const auto load = [&](std::uint32_t index) {
        const auto bits = words[index / pack] >> ((index % pack) * width);
        return Decode(bits & mask, spec.format_);
    };

    /*
     * Channels are packed from the low end of each word. The next mip
     * level may start in the last unused bytes of the previous word.
     */
    if constexpr (std::endian::native == std::endian::little) {
        std::memcpy(words.data(), pixels.data(), pixels.size());
    } else {
        for (std::uint32_t i = 0; i < offsets[1]; ++i) {
            std::uint32_t bits = 0;
            std::memcpy(&bits, pixels.data() + std::size_t(i) * bytes, bytes);
            store(i, bits >> (32 - width));
        }
    }

    /*
     * Pair neighbors in X, then Y, then Z with double intermediates.
     * Odd dimensions drop the unmatched tail. Quantize once per level.
     */
    for (unsigned level = 1; level < spec.levels_; ++level) {
        for (auto out = offsets[level]; out < offsets[level + 1]; ++out) {
            const auto              relative = out - offsets[level];
            auto                    cursor   = relative / spec.channels_;
            auto                    base     = offsets[level - 1] + relative % spec.channels_;
            auto                    stride   = spec.channels_;
            std::array<unsigned, 3> steps{};
            unsigned                axes = 0;
            for (const auto extent : spec.shape_) {
                const auto size = unsigned(std::max(1, extent >> (level - 1)));
                if (size > 1) {
                    steps[axes++] = stride;
                    base += (cursor % (size / 2)) * 2 * stride;
                    cursor /= size / 2;
                }
                stride *= size;
            }
            std::array<double, 8> values{};
            for (unsigned corner = 0; corner < (1u << axes); ++corner) {
                auto index = base;
                for (unsigned axis = 0; axis < axes; ++axis) {
                    if (corner & (1u << axis)) {
                        index += steps[axis];
                    }
                }
                values[corner] = load(index);
            }
            for (auto n = 1u << axes; n > 1; n /= 2) {
                for (unsigned i = 0; i < n / 2; ++i) {
                    values[i] = (values[2 * i] + values[2 * i + 1]) * 0.5;
                }
            }
            store(out, Encode(values[0], spec.format_));
        }
    }
    return words;
}

}  // namespace XOS::Parallix
