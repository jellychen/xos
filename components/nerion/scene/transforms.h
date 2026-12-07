/**
 * @file transforms.h
 * @brief NXR declarations used by this module.
 */

#ifndef NXR_SCENE_TRANSFORMS_H
#define NXR_SCENE_TRANSFORMS_H

#include "../adapter/frame.h"
#include "clip-scale.h"
#include "camera/projection.h"
#include "scene.h"

#include <optional>

namespace XOS::Nerion::Detail {

class LodHistory;

/**
 * @brief Append visible meshes in traversal order and capture the view's world-space lights.
 * @param scene Scene graph to traverse.
 * @param camera Camera controlling projection, layers and LOD.
 * @param aspect Width divided by height for the current viewport.
 * @param viewport Clip adjustment for this View.
 * @param raster Physical raster size of the centered scene projection.
 * @param targetSize Full raster target used by fragment coordinates and off-center projection.
 * @param preserveOffscreen Whether world-space indirect lighting reads off-screen geometry.
 * @param pixelRatio Physical pixels per logical View unit.
 * @param draws Output buffer of material and deformation packets.
 * @param lighting Output buffer of lights visible to this camera.
 * @param shadows Optional generated shadow plan.
 * @param previousLods This View's last accepted automatic selections.
 * @param nextLods This paint's staged selections.
 * @param coverageOnly Collect raster coverage without evaluating lights or sorting for blending.
 * @return Absolute index where opaque rendering ends, if this view contains transmission.
 */
[[nodiscard]] std::optional<std::size_t> AppendSceneDraws(
    const Scene&                 scene,
    const XOS::Nerion::Camera&           camera,
    float                        aspect,
    ClipScale                    viewport,
    PixelSize                    raster,
    PixelSize                    targetSize,
    bool                         preserveOffscreen,
    float                        pixelRatio,
    std::vector<Draw>&           draws,
    SceneLighting&               lighting,
    std::unique_ptr<ShadowPlan>& shadows,
    const LodHistory&            previousLods,
    LodHistory&                  nextLods,
    bool                         coverageOnly = false);

/**
 * @brief Builds a clip-space rectangle transform while preserving depth and the homogeneous
 * coordinate.
 * @param left Horizontal clip-space offset.
 * @param top Vertical clip-space offset.
 * @param scaleX Horizontal clip-space scale.
 * @param scaleY Vertical clip-space scale.
 * @return The affine rectangle transform.
 */
[[nodiscard]] Matrix RectangleMatrix(float left, float top, float scaleX, float scaleY) noexcept;

}  // namespace XOS::Nerion::Detail
#endif
