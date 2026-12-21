/**
 * @file cube-render-target.h
 * @brief Retained GPU cubemap captured by a CubeCamera.
 */

#ifndef NXR_RENDER_SCENE_CUBE_RENDER_TARGET_H
#define NXR_RENDER_SCENE_CUBE_RENDER_TARGET_H

#include "cube-texture.h"

#include <any>

namespace XOS::Nerion {

class Environment;

/**
 * @brief Share an updatable environment cube with scene lighting and classic materials.
 * @details Create the target with std::make_shared, pass it to a CubeCamera and assign
 * GetTexture() to a material's env_map_. Each renderer retains its own last accepted capture.
 * Updating the target preserves the texture identity held by existing materials.
 */
class CubeRenderTarget final {
public:

    /**
     * @brief Set the capture resolution and linear color format.
     * @param faceSize Width and height of each face in pixels, excluding filtering gutters.
     * @param hdr Use half-float color to preserve radiance greater than one.
     * @throws std::invalid_argument If the cube's padded atlas exceeds renderer limits.
     */
    explicit CubeRenderTarget(int faceSize = 128, bool hdr = false);

    /**
     * @brief Return the square face extent without its filtering gutters.
     */
    [[nodiscard]] int FaceSize() const noexcept {
        return face_size_;
    }

    /**
     * @brief Determine whether the GPU capture preserves HDR radiance.
     */
    [[nodiscard]] bool Hdr() const noexcept {
        return hdr_;
    }

    /**
     * @brief Share the same sampleable cube identity across successive captures.
     * @return Borrowed handle. Copy the shared pointer to keep using the texture independently.
     */
    [[nodiscard]] const std::shared_ptr<const CubeTexture>& GetTexture() const noexcept {
        return texture_;
    }

    /**
     * @brief Enable GPU prefiltering on subsequent updates and share the resulting environment.
     * @return Stable handle to assign to Scene::environment_. It has no radiance until the
     * associated CubeCamera is updated on the consuming renderer.
     * @details Call on the renderer's submission thread before CubeCamera::Update.
     */
    [[nodiscard]] std::shared_ptr<const Environment> GetEnvironment();

    /**
     * @brief Optional application data. Starts empty and is ignored by the renderer.
     * @details Assign through a shared const handle. Read with std::any_cast<T>(&user_data_).
     */
    mutable std::any user_data_{};

private:

    friend class Detail::Compositor;

    /**
     * @brief Interior resolution of each face.
     */
    int face_size_;

    /**
     * @brief Select half-float color storage.
     */
    bool hdr_;

    /**
     * @brief Logical identity with one published GPU image per renderer.
     */
    std::shared_ptr<const CubeTexture> texture_;

    /**
     * @brief Created on demand so classic reflection captures do not pay for convolution.
     */
    std::shared_ptr<const Environment> environment_;

    /**
     * @brief Renderer-local scratch key reused for all six face rasters.
     */
    std::shared_ptr<const std::byte> face_storage_ = std::make_shared<const std::byte>();

    /**
     * @brief Renderer-local linear pyramid scratch retained between filtered updates.
     */
    std::shared_ptr<const std::byte> filter_storage_;
};

}  // namespace XOS::Nerion

#endif  // NXR_RENDER_SCENE_CUBE_RENDER_TARGET_H
