/**
 * @file visibility-depth.h
 * @brief Camera-space visibility for horizon sampling in forward materials.
 */

#ifndef NXR_RENDER_SVM_FORWARD_VISIBILITY_DEPTH_H
#define NXR_RENDER_SVM_FORWARD_VISIBILITY_DEPTH_H

#include "../../core/pixel-size.h"
#include "../../scene/clipping-plane.h"

#include <glm/mat4x4.hpp>

#include <memory>
#include <span>

namespace XOS::Nerion {
class Texture;

namespace Detail {
struct Draw;
class DrawMaterialPool;

/**
 * @brief Capture the nearest opaque surface at each reduced-resolution camera sample.
 * @param draws Immutable draw range borrowed from one camera collection.
 * @param view World-to-camera transform with forward along negative Z.
 * @param projection Camera-to-clip transform before viewport and device adjustments.
 * @param size Positive camera viewport dimensions in pixels.
 * @param planes Global world-space half-spaces borrowed during this call.
 * @param localClipping Apply the material's own clipping planes.
 * @param rays Optional output for three stacked planes of depth, placement ID and normal.
 * @return Immutable top-down texture of positive float depths in little-endian RGBA8.
 * Zero denotes empty space. Coordinates store the projection scale and center.
 * @throws std::invalid_argument If either viewport dimension is nonpositive.
 * @throws std::runtime_error If a required morph pose cannot be resolved.
 */
[[nodiscard]] std::shared_ptr<const Texture> BuildVisibilityDepth(
    std::span<const Draw>           draws,
    const glm::mat4&                view,
    const glm::mat4&                projection,
    PixelSize                       size,
    std::span<const ClippingPlane>  planes        = {},
    bool                            localClipping = false,
    std::shared_ptr<const Texture>* rays          = nullptr);

/**
 * @brief Attach the projected image only to draws that read camera depth.
 * @param draws Mutable camera packets with their final material overrides.
 * @param depth Immutable image prepared for these packets.
 * @param rays Camera depth and surface data, null for ordinary AO.
 * @param materials Storage for snapshots shared by all placements in this frame.
 * @throws std::bad_alloc If there is insufficient storage for a new binding.
 */
void BindVisibilityDepth(
    std::span<Draw>                       draws,
    const std::shared_ptr<const Texture>& depth,
    const std::shared_ptr<const Texture>& rays,
    DrawMaterialPool&                     materials);

}  // namespace Detail
}  // namespace XOS::Nerion

#endif  // NXR_RENDER_SVM_FORWARD_VISIBILITY_DEPTH_H
