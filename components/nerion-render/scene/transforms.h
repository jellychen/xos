/**
 * @file transforms.h
 * @brief Collect visible draw ranges and project scene geometry for raster passes.
 */

#ifndef NXR_RENDER_SCENE_TRANSFORMS_H
#define NXR_RENDER_SCENE_TRANSFORMS_H

#include "../core/pixel-size.h"
#include "../core/matrix.h"
#include "../adapter/draw.h"
#include "../adapter/raster-material.h"
#include "../adapter/scene-lighting.h"
#include "../adapter/shadow-plan.h"
#include "clip-scale.h"
#include "capture/capture-shading.h"
#include "camera/projection.h"
#include "scene.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

namespace XOS::Nerion::Detail {

class LodHistory;

/**
 * @brief Identify the camera part of an appended scene draw range.
 */
struct SceneDrawRange {
    /**
     * @brief Number of camera draws before any shadow-only packets.
     */
    std::size_t count_{};

    /**
     * @brief Absolute position of the first transmission backdrop consumer, if present.
     */
    std::optional<std::size_t> transmission_start_;
};

/**
 * @brief Append camera-sorted draw queues and capture the view's world-space lights.
 * @param scene Scene graph to traverse.
 * @param camera Camera controlling projection, layers and LOD.
 * @param aspect Width divided by height for the current viewport.
 * @param viewport Clip adjustment for this View.
 * @param raster Physical raster size of the centered scene projection.
 * @param targetSize Full raster target used by fragment coordinates and off-center projection.
 * @param preserveOffscreen Whether world-space indirect lighting reads off-screen geometry.
 * @param pixelRatio Physical pixels per logical View unit.
 * @param logicalHeight Logical View height used for perspective point attenuation.
 * @param draws Output buffer of material and deformation packets.
 * @param clipping Frame storage for projected material clipping blocks.
 * @param lighting Output buffer of lights visible to this camera.
 * @param shadows Optional generated shadow plan.
 * @param previousLods This View's last accepted automatic selections.
 * @param nextLods This paint's staged selections.
 * @param coverageOnly Collect raster coverage without evaluating lights or sorting for blending.
 * @param background Optional sky packet whose projection is filled for this camera.
 * @param capture World-space shading variant, or empty for projected raster queues.
 * @param environmentShadows Allow the View to opt out of distant-source shadow maps.
 * @param volumeExtent Device limit per grid axis. Zero forces portable projection.
 * @param workbench Optional view-only surface for model inspection.
 * @return Camera draw count and optional transmission start. The output can also contain
 * standalone shadow caster packets beyond the camera range.
 */
[[nodiscard]] SceneDrawRange AppendSceneDraws(
    const Scene&                  scene,
    const XOS::Nerion::Camera&    camera,
    float                         aspect,
    ClipScale                     viewport,
    PixelSize                     raster,
    PixelSize                     targetSize,
    bool                          preserveOffscreen,
    float                         pixelRatio,
    float                         logicalHeight,
    std::vector<Draw>&            draws,
    std::vector<RasterMaterial>&  clipping,
    SceneLighting&                lighting,
    std::unique_ptr<ShadowPlan>&  shadows,
    const LodHistory&             previousLods,
    LodHistory&                   nextLods,
    bool                          coverageOnly       = false,
    const Draw*                   background         = nullptr,
    std::optional<CaptureShading> capture            = std::nullopt,
    bool                          environmentShadows = true,
    int                           volumeExtent       = 0,
    const MeshMaterial*           workbench          = nullptr);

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
