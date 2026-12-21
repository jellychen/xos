/**
 * @file cube-texture-layer.h
 * @brief Binds an immutable cube to a live camera for a fullscreen stage.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_CUBE_TEXTURE_LAYER_H
#define NXR_RENDER_POSTPROCESS_PASS_CUBE_TEXTURE_LAYER_H

#include "../../core/pixel-size.h"

#include <array>
#include <memory>

namespace XOS::Nerion {
class CubeTexture;
class PerspectiveCamera;
}

namespace XOS::Nerion::Detail {

/**
 * @brief Retains color data and borrows the camera that projects it on each composition.
 */
struct CubeTextureLayer {
    /**
     * @brief Cube resource shared by all Views using this effect.
     */
    std::shared_ptr<const CubeTexture> cube_;

    /**
     * @brief Camera owned by the host, valid whenever the effect can be evaluated.
     */
    const PerspectiveCamera* camera_{};

    /**
     * @brief Snapshot perspective slopes and orientation independently of camera position.
     * @param size Size of the receiving image.
     * @param opacity Straight alpha of the cube layer.
     * @return Mode, alpha, ray slopes and camera-to-world quaternion.
     * @throws std::invalid_argument If the camera pose or projection is degenerate.
     */
    [[nodiscard]] std::array<float, 8> Controls(PixelSize size, float opacity) const;
};

}  // namespace XOS::Nerion::Detail
#endif
