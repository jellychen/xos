/**
 * @file cube-texture.cc
 * @brief Pack a cube into a common GPU texture while preserving cross-face filtering.
 */

#include "cube-texture.h"
#include "cube-layout.h"
#include "../adapter/frame-target.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion {
namespace {

using Detail::kCubeColumnAxes;
using Detail::kCubeFaceAxes;
using Detail::kCubeRowAxes;

/**
 * @brief Find a face from a signed unit axis.
 * @param axis One of the six cube axes.
 * @return Index in the loader's face order.
 */
unsigned AxisFace(glm::vec3 axis) noexcept {
    return axis.x != 0 ? unsigned(axis.x < 0)
                       : (axis.y != 0 ? 2u + unsigned(axis.y < 0) : 4u + unsigned(axis.z < 0));
}

/**
 * @brief Fetch the texel nearest to a direction projected to a specific face.
 * @param image Square face with validated RGBA8 pixels.
 * @param face Face basis to project into.
 * @param ray Direction shared across an edge or corner.
 * @return Borrowed address of the nearest RGBA8 texel.
 */
const std::uint8_t* FaceTexel(const Image& image, unsigned face, const glm::vec3& ray) noexcept {
    const auto size       = image.size_.width_;
    const auto axis       = glm::dot(ray, kCubeFaceAxes[face]);
    const auto coordinate = [size, axis](float value) {
        return std::clamp(int((value / axis * 0.5f + 0.5f) * size), 0, size - 1);
    };
    const auto x = coordinate(glm::dot(ray, kCubeColumnAxes[face]));
    const auto y = coordinate(glm::dot(ray, kCubeRowAxes[face]));
    return image.pixels_.data() + (static_cast<std::size_t>(y) * size + x) * 4;
}

/**
 * @brief Average the three neighbors of the missing diagonal sample of a cube corner.
 * @param first First incident face's RGB byte.
 * @param second Second incident face's RGB byte.
 * @param third Third incident face's RGB byte.
 * @param space Transfer function of the bytes.
 * @return Rounded byte in the original encoding.
 */
std::uint8_t CornerAverage(int first, int second, int third, TextureColorSpace space) noexcept {
    if (space == TextureColorSpace::LINEAR) {
        return static_cast<std::uint8_t>((first + second + third + 1) / 3);
    }
    const auto linear = [](int component) {
        const float value = component / 255.0f;
        return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
    };
    const float mean = (linear(first) + linear(second) + linear(third)) / 3;
    const float srgb =
        mean <= 0.0031308f ? 12.92f * mean : 1.055f * std::pow(mean, 1.0f / 2.4f) - 0.055f;
    return static_cast<std::uint8_t>(std::lround(srgb * 255.0f));
}

/**
 * @brief Copy face interiors and surround them with neighbor texels for native bilinear sampling.
 * @param faces Same-size input faces in cube loader order.
 * @param space Shared color encoding.
 * @param filter Native sampler filter.
 * @return Shared sampled image with no cross-face mip levels.
 */
std::shared_ptr<const Texture> PackCube(
    const std::array<const Image*, 6>& faces,
    TextureColorSpace                  space,
    TextureSampling::Filter            filter) {
    const int size = faces.front()->size_.width_;
    // Three tiles span the atlas width, with one gutter texel on each side of every tile.
    if (size < 1 || size > Detail::maxFramebufferExtent / Detail::kCubeColumns - 2) {
        throw std::invalid_argument("CubeTexture face size exceeds the supported atlas extent");
    }
    const auto faceBytes = static_cast<std::size_t>(size) * size * 4;
    for (const auto* image : faces) {
        if (image->size_ != PixelSize{size, size} || image->pixels_.size() != faceBytes) {
            throw std::invalid_argument(
                "CubeTexture requires six equally sized square RGBA8 faces");
        }
    }
    const int side = size + 2;
    Image     result{
            {side * Detail::kCubeColumns, side * Detail::kCubeRows},
            {}
    };
    result.pixels_.resize(static_cast<std::size_t>(result.size_.width_) * result.size_.height_ * 4);
    for (unsigned face = 0; face < faces.size(); ++face) {
        const auto destination = [&](int x, int y) {
            return result.pixels_.data() + Detail::CubeAtlasOffset(side, face, x, y);
        };
        // Preserve the original texels. Only the narrow gutters require face projection.
        for (int row = 0; row < size; ++row) {
            std::copy_n(
                faces[face]->pixels_.data() + std::size_t(row) * size * 4,
                std::size_t(size) * 4,
                destination(0, row));
        }
        for (const int sideSign : {-1, 1}) {
            const auto across  = AxisFace(kCubeColumnAxes[face] * float(sideSign));
            const auto below   = AxisFace(kCubeRowAxes[face] * float(sideSign));
            const int  outside = sideSign < 0 ? -1 : size;
            for (int offset = 0; offset < size; ++offset) {
                const float along = (2 * offset + 1.0f) / size - 1;
                const auto edgeX =
                    kCubeFaceAxes[face] + kCubeFaceAxes[across] + kCubeRowAxes[face] * along;
                const auto edgeY =
                    kCubeFaceAxes[face] + kCubeFaceAxes[below] + kCubeColumnAxes[face] * along;
                std::copy_n(
                    FaceTexel(*faces[across], across, edgeX), 4, destination(outside, offset));
                std::copy_n(
                    FaceTexel(*faces[below], below, edgeY), 4, destination(offset, outside));
            }
            for (const int vertical : {-1, 1}) {
                // The diagonal lies outside all faces. Average the three incident face texels.
                const auto  next   = AxisFace(kCubeRowAxes[face] * float(vertical));
                const auto  corner = kCubeFaceAxes[face] + kCubeFaceAxes[across] + kCubeFaceAxes[next];
                const auto* a      = FaceTexel(*faces[face], face, corner);
                const auto* b      = FaceTexel(*faces[across], across, corner);
                const auto* c      = FaceTexel(*faces[next], next, corner);
                auto*       out    = destination(outside, vertical < 0 ? -1 : size);
                for (int channel = 0; channel < 3; ++channel) {
                    out[channel] = CornerAverage(a[channel], b[channel], c[channel], space);
                }
                out[3] = CornerAverage(a[3], b[3], c[3], TextureColorSpace::LINEAR);
            }
        }
    }
    return std::make_shared<const Texture>(
        std::move(result),
        space,
        TextureSampling{.magnification_ = filter, .minification_ = filter});
}

}  // namespace

/**
 * @brief Initialize one cache identity for the shared cube atlas.
 * @param atlas Packed images and their filtering.
 */
CubeTexture::CubeTexture(std::shared_ptr<const Texture> atlas) noexcept : atlas_(std::move(atlas)) {
}

/**
 * @brief Validate and pack six caller-provided images.
 * @param faces Images in signed axis order.
 * @param colorSpace Source RGB encoding.
 * @param filter Native minification and magnification filter.
 * @return Packed cube and its shared upload identity.
 */
std::shared_ptr<const CubeTexture> CubeTexture::FromFaces(
    std::span<const Image, 6> faces,
    TextureColorSpace         colorSpace,
    TextureSampling::Filter   filter) {
    std::array<const Image*, 6> sources;
    std::ranges::transform(faces, sources.begin(), [](const Image& image) { return &image; });
    return std::shared_ptr<const CubeTexture>(
        new CubeTexture(PackCube(sources, colorSpace, filter)));
}

/**
 * @brief Decode all faces, then validate the common dimensions while packing the atlas.
 * @param paths Local source filenames in signed axis order.
 * @param colorSpace Source RGB encoding.
 * @param filter Native minification and magnification filter.
 * @return Packed cube and its shared upload identity.
 */
std::shared_ptr<const CubeTexture> CubeTexture::Load(
    std::span<const std::filesystem::path, 6> paths,
    TextureColorSpace                         colorSpace,
    TextureSampling::Filter                   filter) {
    std::array<std::shared_ptr<const Texture>, 6> loaded;
    std::array<const Image*, 6>                   sources;
    for (std::size_t face = 0; face < paths.size(); ++face) {
        loaded[face]  = Texture::Load(paths[face], colorSpace);
        sources[face] = &loaded[face]->GetImage();
    }
    return std::shared_ptr<const CubeTexture>(
        new CubeTexture(PackCube(sources, colorSpace, filter)));
}

}  // namespace XOS::Nerion
