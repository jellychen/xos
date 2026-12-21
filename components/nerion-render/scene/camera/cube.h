/**
 * @file cube.h
 * @brief Capture the scene from six directions around a scene graph node.
 */

#ifndef NXR_RENDER_SCENE_CAMERA_CUBE_H
#define NXR_RENDER_SCENE_CAMERA_CUBE_H

#include "../object-3d.h"
#include "../cube-render-target.h"

namespace XOS::Nerion {

class Isolated;
class Scene;

namespace Detail {
class Compositor;
}

/**
 * @brief Render the surroundings into a persistent GPU cube texture.
 * @details Mount the camera under a scene node or set its position directly. Set its layers
 * to skip reflective receivers or hide them during Update. Attach the target texture to a
 * Lambert or Phong material via env_map_ and render the scene using a display camera. As
 * with a mounted PerspectiveCamera, the lens uses a rigid orientation at its world position.
 */
class CubeCamera final : public Object3D {
public:

    /**
     * @brief Configure the volume sampled by the six perspectives.
     * @param nearPlane Positive near distance in world units.
     * @param farPlane Far distance greater than nearPlane, or positive infinity.
     * @param target Shared destination for the captured radiance.
     * @throws std::invalid_argument If the clip distances or target are invalid.
     */
    CubeCamera(float nearPlane, float farPlane, std::shared_ptr<const CubeRenderTarget> target);

#if !defined(NXR_RENDER_DISABLE_REALTIME)
    /**
     * @brief Submit all six faces and publish them together on the renderer's graphics queue.
     * @param renderer Renderer on its submission thread.
     * @param scene Source scene evaluated synchronously while recording the update.
     * @details The update is offscreen, uses scene lighting and shadows, and preserves the
     * previously published texture while recording. Screen-space View effects are excluded.
     */
    void Update(Isolated& renderer, const Scene& scene) const;
#endif

private:

    friend class Detail::Compositor;

    /**
     * @brief Near and far distances shared by all six views, in world units.
     */
    float near_plane_;
    float far_plane_;

    /**
     * @brief Keep the logical cubemap destination alive with this camera.
     */
    std::shared_ptr<const CubeRenderTarget> target_;
};

}  // namespace XOS::Nerion

#endif  // NXR_RENDER_SCENE_CAMERA_CUBE_H
