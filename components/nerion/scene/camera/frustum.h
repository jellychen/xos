/**
 * @file frustum.h
 * @brief Tests local geometry bounds against the shared zero-to-one clip volume.
 */

#ifndef NXR_SCENE_CAMERA_FRUSTUM_H
#define NXR_SCENE_CAMERA_FRUSTUM_H

#include "../../core/matrix.h"
#include "../../core/pixel-size.h"
#include "../geometry-bounds.h"

#include <array>
#include <cmath>
#include <limits>

namespace XOS::Nerion::Detail {

/**
 * @brief Camera half-spaces with guard pixels for jittered or multisampled rendering.
 */
class CameraFrustum final {
public:

    /**
     * @brief Extract world-space clip planes from the centered camera matrix.
     * @param clipFromWorld Shared Vulkan/Metal-style clip transform with depth in [0, W].
     * @param raster Physical View size used to pad the lateral planes by one pixel.
     */
    CameraFrustum(const Matrix& clipFromWorld, PixelSize raster) noexcept {
        const auto axes       = glm::transpose(clipFromWorld);
        const auto horizontal = axes[3] * (1 + 2.0f / raster.width_);
        const auto vertical   = axes[3] * (1 + 2.0f / raster.height_);
        // Test the lateral planes first. They reject wide scenes before examining depth.
        planes_ = {
            horizontal + axes[0],
            horizontal - axes[0],
            vertical + axes[1],
            vertical - axes[1],
            axes[2],
            axes[3] - axes[2]};
    }

    /**
     * @brief Reject a local box only when all its corners lie outside a single clip plane.
     * @param local Cached finite triangle bounds.
     * @param world Local-to-world transform, including inherited scale or shear.
     * @return True when the box cannot touch the padded physical viewport.
     */
    [[nodiscard]] bool Excludes(const GeometryBounds& local, const Matrix& world) const noexcept {
        const auto center =
            world * glm::vec4{local.center_.x_, local.center_.y_, local.center_.z_, 1};
        for (const auto& plane : planes_) {
            // If this interior point passes the plane, the whole box cannot lie outside it.
            if (glm::dot(center, plane) >= 0) {
                continue;
            }
            const auto q = glm::transpose(world) * plane;
            // The support corner maximizes the half-space expression over the box.
            const glm::vec4 support{
                q.x >= 0 ? local.maximum_.x_ : local.minimum_.x_,
                q.y >= 0 ? local.maximum_.y_ : local.minimum_.y_,
                q.z >= 0 ? local.maximum_.z_ : local.minimum_.z_,
                1};
            const auto  terms    = support * q;
            const float distance = terms.x + terms.y + terms.z + terms.w;
            // Keep uncertain and near-coplanar boxes so finite arithmetic cannot open a seam.
            const auto  magnitude = glm::abs(terms);
            const float error     = 8 * std::numeric_limits<float>::epsilon() *
                                (1 + magnitude.x + magnitude.y + magnitude.z + magnitude.w);
            if (distance < -error) {
                return true;
            }
        }
        return false;
    }

private:

    /**
     * @brief Left, right, bottom, top, near and far half-spaces with inward-facing normals.
     */
    std::array<glm::vec4, 6> planes_;
};

}  // namespace XOS::Nerion::Detail
#endif
