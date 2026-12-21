/**
 * @file cube-texture.h
 * @brief Immutable six-face texture in Three.js cube loader order.
 */

#ifndef NXR_RENDER_SCENE_CUBE_TEXTURE_H
#define NXR_RENDER_SCENE_CUBE_TEXTURE_H

#include "texture.h"
#include "../postprocess/post-capture.h"

#include <any>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <utility>

namespace XOS::Nerion {

class CubeRenderTarget;
class Environment;

namespace Detail {
class Compositor;
}

/**
 * @brief Share six-face color for materials or ordered post-processing layers.
 * @details Face order is +X, -X, +Y, -Y, +Z, -Z. Each face uses top-down image rows.
 */
class CubeTexture final {
public:

    /**
     * @brief Upload-ready cubemap from six equally sized square RGBA8 images.
     * @param faces Original faces borrowed while packing their texels.
     * @param colorSpace Shared encoding of the source RGB bytes.
     * @param filter Texture filtering within the level.
     * @return Shared immutable cube texture, with face alpha retained for compositing.
     * @throws std::invalid_argument If faces differ in extent or their pixel storage is invalid.
     */
    [[nodiscard]] static std::shared_ptr<const CubeTexture> FromFaces(
        std::span<const Image, 6> faces,
        TextureColorSpace         colorSpace = TextureColorSpace::SRGB,
        TextureSampling::Filter   filter     = TextureSampling::Filter::LINEAR);

    /**
     * @brief Load six local PNG or JPEG images in Three.js face order.
     * @param paths Face filenames in +X, -X, +Y, -Y, +Z, -Z order.
     * @param colorSpace Shared encoding of the source RGB bytes.
     * @param filter Texture filtering within the level.
     * @return Shared immutable cube texture.
     * @throws std::runtime_error If any image cannot be decoded.
     * @throws std::invalid_argument If the decoded faces do not share a valid square extent.
     */
    [[nodiscard]] static std::shared_ptr<const CubeTexture> Load(
        std::span<const std::filesystem::path, 6> paths,
        TextureColorSpace                         colorSpace = TextureColorSpace::SRGB,
        TextureSampling::Filter                   filter     = TextureSampling::Filter::LINEAR);

    /**
     * @brief Borrow the packed 3×2 atlas with one seamless gutter around each face.
     * @return Immutable upload source, or null for a renderer-local CubeRenderTarget.
     */
    [[nodiscard]] const std::shared_ptr<const Texture>& Atlas() const noexcept {
        return atlas_;
    }

    /**
     * @brief Optional application data. Starts empty and is ignored by the renderer.
     * @details Assign through a shared const handle. Read with std::any_cast<T>(&user_data_).
     */
    mutable std::any user_data_{};

private:

    friend class CubeRenderTarget;
    friend class Environment;
    friend class Detail::Compositor;

    /**
     * @brief Keep the packed faces under a single resource identity.
     * @param atlas Complete padded face atlas.
     */
    explicit CubeTexture(std::shared_ptr<const Texture> atlas) noexcept;

    /**
     * @brief Keep one logical capture identity without owning any native device resources.
     * @param capture Logical handle for the renderer's published atlas.
     */
    explicit CubeTexture(PostCapture capture) noexcept : capture_(std::move(capture)) {
    }

    /**
     * @brief Atlas shared by every stage sampling the cube.
     */
    std::shared_ptr<const Texture> atlas_;

    /**
     * @brief Present for cubes rendered by the renderer rather than uploaded from images.
     */
    std::optional<PostCapture> capture_;
};

}  // namespace XOS::Nerion
#endif
