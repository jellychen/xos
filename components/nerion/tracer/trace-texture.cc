/**
 * @file trace-texture.cc
 * @brief Evaluate Nerion image textures in linear color at trace intersections.
 */

#include "trace-texture.h"

#include "../scene/cube-layout.h"
#include "../scene/ibl/cube-level.h"
#include "../scene/ibl/prefiltered-environment.h"

#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Resolve an integer texel coordinate according to the texture sampler.
 * @param texel Signed coordinate before edge handling.
 * @param extent Positive texture dimension.
 * @param wrap Sampler edge policy.
 * @return In-range coordinate.
 */
int WrapTexel(int texel, int extent, TextureSampling::Wrap wrap) noexcept {
    if (wrap == TextureSampling::Wrap::CLAMP) {
        return std::clamp(texel, 0, extent - 1);
    }
    const int period  = wrap == TextureSampling::Wrap::REPEAT ? extent : extent * 2;
    const int wrapped = ((texel % period) + period) % period;
    return wrapped < extent ? wrapped : period - 1 - wrapped;
}

/**
 * @brief Decode one channel of an sRGB texture.
 * @param value Encoded channel in [0, 1].
 * @return Scene-linear intensity.
 */
float DecodeSrgb(float value) noexcept {
    return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
}

/**
 * @brief Read a texture texel, optionally decoding Nerion's RGBM radiance storage.
 * @param texture Immutable image or half-float texture.
 * @param x Wrapped column.
 * @param y Wrapped row.
 * @param rgbm Whether to expand normalized RGB by the stored radiance multiplier.
 * @return Linear sample.
 */
glm::vec4 ReadTexel(const Texture& texture, int x, int y, bool rgbm) noexcept {
    const auto offset = (static_cast<std::size_t>(y) * texture.GetImage().size_.width_ + x) * 4;
    if (texture.IsRgba16f()) {
        std::array<std::uint16_t, 4> half{};
        std::memcpy(
            half.data(), texture.PixelBytes().data() + offset * sizeof(half[0]), sizeof(half));
        return {
            glm::unpackHalf1x16(half[0]),
            glm::unpackHalf1x16(half[1]),
            glm::unpackHalf1x16(half[2]),
            glm::unpackHalf1x16(half[3])};
    }
    const auto& pixels = texture.GetImage().pixels_;
    const auto* bytes  = pixels.data() + offset;
    glm::vec4   value  = glm::vec4{bytes[0], bytes[1], bytes[2], bytes[3]} / 255.0f;
    if (rgbm) {
        value = {glm::vec3{value} * (value.a * kRgbmEnvironmentMaximum), 1};
    } else if (texture.ColorSpace() == TextureColorSpace::SRGB) {
        // Decode before bilinear interpolation, as the raster samplers do for sRGB textures.
        static const auto linear = [] {
            std::array<float, 256> table{};
            for (unsigned i = 0; i < table.size(); ++i) {
                table[i] = DecodeSrgb(static_cast<float>(i) / 255);
            }
            return table;
        }();
        value = {linear[bytes[0]], linear[bytes[1]], linear[bytes[2]], value.a};
    }
    return value;
}

/**
 * @brief Filter texture coordinates in texel units, with integer positions at texel centers.
 * @param texture Immutable input image.
 * @param point Position in texel-center coordinates.
 * @param sampling Edge and filter controls.
 * @param rgbm Whether this is a packed radiance atlas.
 * @return Linear filtered RGBA.
 */
glm::vec4 FilterTexels(
    const Texture&         texture,
    glm::vec2              point,
    const TextureSampling& sampling,
    bool                   rgbm) noexcept {
    const auto size = texture.GetImage().size_;
    const auto read = [&](int x, int y) {
        return ReadTexel(
            texture,
            WrapTexel(x, size.width_, sampling.wrap_u_),
            WrapTexel(y, size.height_, sampling.wrap_v_),
            rgbm);
    };
    if (sampling.magnification_ == TextureSampling::Filter::NEAREST) {
        return read(
            static_cast<int>(std::floor(point.x + 0.5f)),
            static_cast<int>(std::floor(point.y + 0.5f)));
    }
    const auto lower    = glm::floor(point);
    const auto fraction = point - lower;
    const int  x        = static_cast<int>(lower.x);
    const int  y        = static_cast<int>(lower.y);
    return glm::mix(
        glm::mix(read(x, y), read(x + 1, y), fraction.x),
        glm::mix(read(x, y + 1), read(x + 1, y + 1), fraction.x),
        fraction.y);
}

/**
 * @brief Bound extreme authored UVs before converting to integer texel coordinates.
 * @param coordinate Finite transformed UV.
 * @param wrap Sampler edge policy.
 * @return Coordinate with the same sampler result in a bounded range.
 */
float WrapCoordinate(float coordinate, TextureSampling::Wrap wrap) noexcept {
    if (!std::isfinite(coordinate)) {
        return 0;
    }
    if (wrap == TextureSampling::Wrap::CLAMP) {
        return std::clamp(coordinate, 0.0f, 1.0f);
    }
    return std::fmod(coordinate, wrap == TextureSampling::Wrap::REPEAT ? 1.0f : 2.0f);
}

}  // namespace

/**
 * @brief Sample a material texture using its UV transform and base-level sampler.
 * @param texture Immutable texture source.
 * @param uv UV on the texture's selected channel.
 * @return Linear color or white for an empty source.
 */
glm::vec4 SampleTraceTexture(const Texture& texture, glm::vec2 uv) noexcept {
    const auto size = texture.GetImage().size_;
    if (size.width_ <= 0 || size.height_ <= 0 || texture.PixelBytes().empty()) {
        return glm::vec4{1};
    }
    const auto& transform = texture.UvTransform();
    const auto& sampling  = texture.Sampling();
    const float s         = transform[0] * uv.x + transform[1] * uv.y + transform[2];
    const float t         = transform[4] * uv.x + transform[5] * uv.y + transform[6];
    const auto  point =
        glm::vec2{
            WrapCoordinate(s, sampling.wrap_u_) * size.width_,
            WrapCoordinate(t, sampling.wrap_v_) * size.height_} -
        0.5f;
    return FilterTexels(texture, point, sampling, false);
}

/**
 * @brief Read a direction from the same padded cubemap layout used by Nerion's raster shaders.
 * @param texture CPU-readable atlas.
 * @param direction Unit world direction.
 * @param rotation Environment yaw in radians.
 * @param blur Perceptual roughness between zero and one.
 * @return Filtered linear radiance.
 */
glm::vec3 SampleTraceEnvironment(
    const Texture&   texture,
    const glm::vec3& direction,
    float            rotation,
    float            blur) noexcept {
    const auto size = texture.GetImage().size_;
    const auto rgbm = !texture.IsRgba16f();
    if (texture.PixelBytes().empty()) {
        return {};
    }
    if (size.width_ == 1 && size.height_ == 1) {
        return ReadTexel(texture, 0, 0, rgbm);
    }
    auto lookup = direction;
    if (rotation != 0) {
        const auto cosine = std::cos(rotation);
        const auto sine   = std::sin(rotation);
        lookup            = {
            cosine * direction.x + sine * direction.z,
            direction.y,
            cosine * direction.z - sine * direction.x};
    }
    const auto location = ProjectCube(lookup);
    const int  base     = size.width_ / kCubeColumns - 2;
    const int  last =
        size.height_ == kCubeRows * (base + 2)
             ? 0
             : std::max(0, static_cast<int>(std::bit_width(static_cast<unsigned>(base))) - 4);
    const float lod    = std::clamp(blur, 0.0f, 1.0f) * last;
    const auto  sample = [&](int level) {
        const int  extent = base >> level;
        const int  stride = extent + 2;
        const int  left   = level < 2 ? 0 : kCubeColumns * (base / 2 + 2);
        const int  top    = CompactCubeBandTop(base, level);
        const auto origin = glm::vec2{
            left + (location.face_ % kCubeColumns) * stride,
            top + (location.face_ / kCubeColumns) * stride};
        return glm::vec3{FilterTexels(
            texture, origin + 0.5f + location.uv_ * float(extent), TextureSampling{}, rgbm)};
    };
    const int  level    = static_cast<int>(lod);
    const auto low      = sample(level);
    const auto fraction = lod - level;
    return fraction > 0 ? glm::mix(low, sample(level + 1), fraction) : low;
}

/**
 * @brief Sample one mip of a material cube, with cross-face gutters retained by Nerion.
 * @param texture Packed material cubemap.
 * @param direction Lookup heading in cube space.
 * @return Linear cube texture color.
 */
glm::vec3 SampleTraceCube(const Texture& texture, const glm::vec3& direction) noexcept {
    const auto atlas  = texture.GetImage().size_;
    const auto stride = atlas.width_ / kCubeColumns;
    if (stride <= 2 || atlas.height_ < kCubeRows * stride || texture.PixelBytes().empty()) {
        return {};
    }
    const auto location = ProjectCube(direction);
    const auto origin   = glm::vec2{
        (location.face_ % kCubeColumns) * stride, (location.face_ / kCubeColumns) * stride};
    return FilterTexels(
        texture, origin + 0.5f + location.uv_ * float(stride - 2), texture.Sampling(), false);
}

}  // namespace XOS::Nerion::Detail
