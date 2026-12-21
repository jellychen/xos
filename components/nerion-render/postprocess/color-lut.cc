/**
 * @file color-lut.cc
 * @brief Pack and load immutable three-dimensional lookup volumes.
 */

#include "color-lut.h"
#include "../scene/texture.h"
#include "common/files/util.h"

#include <glm/gtc/packing.hpp>
#include <glm/common.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <stdexcept>
#include <system_error>

namespace XOS::Nerion {
namespace {

/**
 * @brief Measure a validated cubic lattice without overflowing its element count.
 * @param size Side length of the volume.
 * @return Number of voxels.
 */
std::size_t VoxelCount(unsigned size) {
    if (size < 2 || size > 256) {
        throw std::invalid_argument("Color LUT size must be between 2 and 256");
    }
    return std::size_t{size} * size * size;
}

/**
 * @brief Validate one RGB input axis and calculate scale in scene units.
 * @param minimum Value at the first lattice point.
 * @param maximum Value at the last lattice point.
 * @return Uniform scale used to normalize the input before sampling.
 */
float InverseRange(float minimum, float maximum) {
    const float span    = maximum - minimum;
    const float inverse = 1.0f / span;
    if (!std::isfinite(span) || !std::isfinite(inverse) || inverse <= 0) {
        throw std::invalid_argument("Color LUT input domain must be finite and increasing");
    }
    return inverse;
}

}  // namespace

/**
 * @brief Store packed GPU texels and the normalization constants.
 * @param size Number of voxels on one axis.
 * @param minimum First input color covered by the table.
 * @param maximum Last input color covered by the table.
 * @param texels Packed RGBA voxels to move into the owned volume.
 */
ColorLut::ColorLut(unsigned size, Vec3 minimum, Vec3 maximum, Storage texels)
    : size_(size),
      minimum_(minimum),
      inverse_domain_{
          InverseRange(minimum.x_, maximum.x_),
          InverseRange(minimum.y_, maximum.y_),
          InverseRange(minimum.z_, maximum.z_)},
      texels_(std::move(texels)) {
}

/**
 * @brief Interpolate the eight neighboring texels in their native storage format.
 * @param color Input RGB before display conversion.
 * @return Graded RGB, or the original value for nonfinite input.
 */
glm::vec3 ColorLut::Sample(glm::vec3 color) const noexcept {
    if (!std::isfinite(color.x) || !std::isfinite(color.y) || !std::isfinite(color.z)) {
        return color;
    }
    const auto scaled = (color - minimum_.ToGlm()) * inverse_domain_.ToGlm();
    const auto grid   = glm::clamp(scaled, 0.f, 1.f) * float(size_ - 1);
    const auto low    = glm::uvec3(grid);
    const auto high   = glm::min(low + 1u, glm::uvec3(size_ - 1));
    const auto t      = glm::fract(grid);
    return std::visit(
        [&](const auto& storage) {
            const auto read = [&](unsigned x, unsigned y, unsigned z) {
                const auto* p = storage.data() + 4 * (x + size_ * (y + z * size_));
                if constexpr (sizeof(*p) == 1) {
                    return glm::vec3{p[0], p[1], p[2]} / 255.f;
                } else {
                    return glm::vec3{
                        glm::unpackHalf1x16(p[0]),
                        glm::unpackHalf1x16(p[1]),
                        glm::unpackHalf1x16(p[2])};
                }
            };
            const auto slice = [&](unsigned z) {
                const auto row = [&](unsigned y) {
                    return glm::mix(read(low.x, y, z), read(high.x, y, z), t.x);
                };
                return glm::mix(row(low.y), row(high.y), t.y);
            };
            return glm::mix(slice(low.z), slice(high.z), t.z);
        },
        texels_);
}

std::shared_ptr<const ColorLut> ColorLut::FromSamples(
    unsigned              size,
    std::span<const Vec3> samples,
    const Vec3&           minimum,
    const Vec3&           maximum) {
    if (samples.size() != VoxelCount(size)) {
        throw std::invalid_argument("Wrong number of samples for the color LUT size");
    }
    std::vector<std::uint16_t> texels;
    texels.reserve(samples.size() * 4);
    for (const auto& rgb : samples) {
        for (const float channel : {rgb.x_, rgb.y_, rgb.z_}) {
            if (!std::isfinite(channel) || std::abs(channel) > 65504.0f) {
                throw std::invalid_argument(
                    "Color LUT samples must fit the finite half-float range");
            }
            texels.push_back(glm::packHalf1x16(channel));
        }
        texels.push_back(0x3c00);  // One in the native upload's unused alpha channel.
    }
    return std::shared_ptr<const ColorLut>(new ColorLut(size, minimum, maximum, std::move(texels)));
}

std::shared_ptr<const ColorLut> ColorLut::FromImageStrip(const Image& image, bool flipVertical) {
    const int  width      = image.size_.width_;
    const int  height     = image.size_.height_;
    const bool horizontal = width > height;
    const int  axis       = std::min(width, height);
    if (axis < 2 || axis > 256 || std::max(width, height) != axis * axis) {
        throw std::invalid_argument("Color LUT image must contain a horizontal or vertical strip");
    }
    const auto count = VoxelCount(static_cast<unsigned>(axis));
    if (image.pixels_.size() != count * 4) {
        throw std::invalid_argument("Incomplete RGBA8 lookup strip");
    }
    std::vector<std::uint8_t> texels;
    texels.reserve(count * 4);
    for (int blue = 0; blue < axis; ++blue) {
        for (int green = 0; green < axis; ++green) {
            const int  x     = horizontal ? blue * axis : 0;
            const int  y     = horizontal ? green : blue * axis + green;
            const auto start = std::size_t(flipVertical ? height - 1 - y : y) * width * 4 + x * 4;
            for (int red = 0; red < axis; ++red) {
                const auto  offset = start + red * 4;
                const auto* source = image.pixels_.data() + offset;
                texels.insert(texels.end(), {source[0], source[1], source[2], 255});
            }
        }
    }
    return std::shared_ptr<const ColorLut>(
        new ColorLut(static_cast<unsigned>(axis), {}, {1, 1, 1}, std::move(texels)));
}

std::shared_ptr<const ColorLut> ColorLut::Load(
    const std::filesystem::path& path,
    bool                         flipVertical) {
    auto extension = path.extension().string();
    std::ranges::transform(extension, extension.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    if (extension == ".png" || extension == ".jpg" || extension == ".jpeg") {
        return FromImageStrip(
            Texture::Load(path, TextureColorSpace::LINEAR)->GetImage(), flipVertical);
    }
    if (extension != ".cube" && extension != ".3dl") {
        throw std::invalid_argument("Unsupported color LUT file extension");
    }
    // Bound text ingestion while allowing a 256³ file with ordinary decimal precision.
    const auto source = XOS::Common::ReadFile(path, std::size_t{1024} * 1024 * 1024);
    if (!source) {
        throw std::system_error(source.GetError(), "Reading color LUT");
    }
    const auto&            bytes = source.GetValue();
    const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return extension == ".cube" ? ParseCube(text) : Parse3dl(text);
}

bool ColorLut::IsHalfFloat() const noexcept {
    return std::holds_alternative<std::vector<std::uint16_t>>(texels_);
}

std::span<const std::byte> ColorLut::Texels() const noexcept {
    return std::visit([](const auto& texels) { return std::as_bytes(std::span{texels}); }, texels_);
}

}  // namespace XOS::Nerion
