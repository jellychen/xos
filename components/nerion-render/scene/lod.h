/**
 * @file lod.h
 * @brief Select detail meshes or subtrees by distance to a camera.
 */

#ifndef NXR_RENDER_SCENE_LOD_H
#define NXR_RENDER_SCENE_LOD_H

#include "lod-level.h"
#include "object-3d.h"

#include <cstddef>

namespace XOS::Nerion {

class Camera;

namespace Detail {
class LodHistory;
}

/**
 * @brief A scene node with distance-ordered alternatives, selected once per scene draw.
 * @details Attach near and far subtrees with AddLevel. A SceneView selects one using its camera;
 * camera distance is divided by zoom. Each View retains its own previous selection for
 * hysteresis. Authored visibility supplies the initial hysteresis state. A selected multi-level
 * alternative becomes visible to that View. Ordinary children added with Add are always visited.
 */
class LOD final : public Object3D {
public:

    /**
     * @brief Register a subtree at a threshold, reparenting it if necessary.
     * @param object Object adopted by this LOD. Readding an alternative updates its settings.
     * @param distance Minimum distance in world units, interpreted as an absolute value.
     * @param hysteresis Fraction in [0, 1] by which an active threshold is lowered.
     * @return This LOD, for chaining multiple levels.
     * @throws std::invalid_argument If the object cannot be adopted or a control is invalid.
     */
    LOD& AddLevel(std::shared_ptr<Object3D> object, float distance = 0, float hysteresis = 0);

    /**
     * @brief Remove and detach the first alternative at a distance.
     * @param distance Exact authored threshold in world units.
     * @return Whether a matching level was found and detached.
     */
    bool RemoveLevel(float distance) noexcept;

    /**
     * @brief Borrow alternatives sorted by increasing threshold until the next graph edit.
     * @return Read-only span of child and threshold entries.
     */
    [[nodiscard]] std::span<const LodLevel> Levels() const noexcept {
        return levels_;
    }

    /**
     * @brief Look up an alternative at the given distance without View history.
     * @param distance Zoom-adjusted distance to look up.
     * @return Selected child, or null for an empty LOD. Below the first threshold uses level 0.
     */
    [[nodiscard]] const Object3D* GetObjectForDistance(double distance) const noexcept;

    /**
     * @brief Select the fallback or manually driven alternative.
     * @param index Zero-based index into Levels().
     * @throws std::out_of_range If the index refers to no alternative.
     */
    void SetLevel(std::size_t index);

    /**
     * @brief Update the manual alternative from a camera, using the previous manual selection.
     * @param camera Camera supplying the world-space position and zoom.
     * @see auto_update_
     */
    void Update(const Camera& camera);

    /**
     * @brief Read the manual selection. Automatic selections belong to individual Views.
     * @return Current manual level, or zero when no levels are registered.
     */
    [[nodiscard]] std::size_t GetCurrentLevel() const noexcept {
        return manual_level_.value_or(0);
    }

    /**
     * @brief Select levels from each rendering camera. Disable to use SetLevel or Update.
     */
    bool auto_update_{true};

private:

    friend class Detail::LodHistory;

    /**
     * @brief Remove an alternative when the underlying child is removed or reparented.
     * @param child Scene node being detached.
     */
    void OnChildRemoved(const Object3D& child) noexcept override;

    /**
     * @brief Search thresholds, lowering the return threshold only for the previous level.
     * @param distance Zoom-adjusted eye distance.
     * @param previous Previously selected index, or an out-of-range value for no history.
     * @param initialVisibility Whether authored visibility gives the initial active levels.
     * @return Selected level index, or zero when empty.
     */
    [[nodiscard]] std::size_t SelectIndex(
        double      distance,
        std::size_t previous,
        bool        initialVisibility = false) const noexcept;

    /**
     * @brief Measure the camera's normalized distance to this node's world origin.
     * @param eye World-space position of the camera.
     * @param origin World-space origin of the LOD node.
     * @param zoom Camera magnification.
     * @return Camera distance divided by zoom.
     */
    [[nodiscard]] static double CameraDistance(Vec3 eye, Vec3 origin, float zoom) noexcept;

    /**
     * @brief Ordered, non-owning metadata for alternatives held by the base child list.
     */
    std::vector<LodLevel> levels_;

    /**
     * @brief Selection for manual use and initialization of a View's history.
     */
    std::optional<std::size_t> manual_level_;

    /**
     * @brief Weak keys distinguish a retired LOD from another placed at the same address.
     */
    std::shared_ptr<const std::byte> state_key_{std::make_shared<const std::byte>()};

    /**
     * @brief Invalidate retained indices after a level is removed, inserted or reordered.
     */
    std::uint64_t revision_{};
};

}  // namespace XOS::Nerion
#endif
