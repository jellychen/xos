/**
 * @file lod-history.h
 * @brief View-local automatic selections, staged alongside the matching scene image.
 */

#ifndef NXR_RENDER_SCENE_LOD_HISTORY_H
#define NXR_RENDER_SCENE_LOD_HISTORY_H

#include "../core/vec3.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <utility>

namespace XOS::Nerion {

class Camera;
class LOD;
class Object3D;
class Scene;

namespace Detail {

/**
 * @brief Retain automatic LOD indices for one completed paint on one SceneView.
 */
class LodHistory final {
public:

    /**
     * @brief Tag an empty staging history with the scene and camera about to be painted.
     * @param scene Scene borrowed for the duration of the paint.
     * @param camera Camera used to evaluate the current world transforms.
     */
    void Begin(const Scene& scene, const Camera& camera) noexcept;

    /**
     * @brief Accept freshly evaluated selections while retaining temporarily hidden alternatives.
     * @param staged Disposable history from a successful paint.
     */
    void Accept(LodHistory&& staged) noexcept;

    /**
     * @brief Select one subtree and remember its index for the next accepted paint.
     * @param lod Nonempty alternatives at this scene node.
     * @param origin Node's world origin.
     * @param camera Camera borrowed by the current View.
     * @param eye Camera eye resolved in world space once per View.
     * @param match Whether the LOD node shares any layer with this camera.
     * @param previous History stored with the last completed image.
     * @return Selected child, still owned by the LOD. Null leaves authored visibility in use.
     */
    [[nodiscard]] const Object3D* Select(
        const LOD&        lod,
        Vec3              origin,
        const Camera&     camera,
        Vec3              eye,
        bool              match,
        const LodHistory& previous);

private:

    /**
     * @brief Identity of the scene used by this paint. Pointer is compared only.
     */
    const Scene* scene_{};

    /**
     * @brief Identity of the camera used by this paint. Pointer is compared only.
     */
    const Camera* camera_{};

    /**
     * @brief Generation and selected index, keyed by LOD lifetime.
     */
    std::map<
        std::weak_ptr<const std::byte>,
        std::pair<std::uint64_t, std::size_t>,
        std::owner_less<>>
        selections_;
};

}  // namespace Detail
}  // namespace XOS::Nerion
#endif
