/**
 * @file array.h
 * @brief Compose independently projected subviews of one shared scene.
 */

#ifndef NXR_RENDER_SCENE_CAMERA_ARRAY_H
#define NXR_RENDER_SCENE_CAMERA_ARRAY_H

#include "../../view/scene-view.h"
#include "../../view/view-group.h"

namespace XOS::Nerion {

/**
 * @brief Attach cameras to logical viewports and pass the array to Isolated::Render.
 * @details Each SceneView owns its depth and effect history. Later views compose
 * over earlier views. Use the ordinary ViewGroup operations to detach or reorder them.
 */
class ArrayCamera final : public ViewGroup {
public:

    /**
     * @brief Retain one scene for every camera added to this group.
     * @param scene Non-null scene shared by all projections.
     * @throws std::invalid_argument If the scene is missing.
     */
    explicit ArrayCamera(const std::shared_ptr<const Scene>& scene);

    /**
     * @brief Append an independently culled camera viewport.
     * @param camera Perspective or orthographic projection retained by the child.
     * @param viewport Top-left origin and positive extents in logical pixels.
     * @return Attached view. Use SetBounds to resize or SetPostEffects to edit its stack.
     * @throws std::invalid_argument For a missing camera or unusable viewport.
     */
    std::shared_ptr<SceneView> AddCamera(
        const std::shared_ptr<const Camera>& camera,
        Rect                                 viewport);

private:

    /**
     * @brief Scene owner retained across child removal and reattachment.
     */
    std::shared_ptr<const Scene> scene_;
};

}  // namespace XOS::Nerion
#endif
