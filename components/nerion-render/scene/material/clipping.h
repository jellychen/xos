/**
 * @file clipping.h
 * @brief World-space cutting planes and shadow policy shared by scene materials.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_CLIPPING_H
#define NXR_RENDER_SCENE_MATERIAL_CLIPPING_H

#include "../clipping-plane.h"

#include <memory>
#include <span>
#include <vector>

namespace XOS::Nerion {

/**
 * @brief Set planes once, then assign the settings to as many materials as needed.
 * @details Set Scene::local_clipping_enabled_ to apply the planes in that Scene.
 */
class MaterialClipping final {
public:

    /**
     * @brief Replace the immutable plane list. An empty span clears the list.
     * @param planes World-space equations with finite coefficients and nonzero normals.
     * @throws std::invalid_argument If an equation is invalid or the plane limit is exceeded.
     */
    void SetPlanes(std::span<const ClippingPlane> planes);

    /**
     * @brief Borrow the current list until the settings are replaced or destroyed.
     * @return Planes in their authored order.
     */
    [[nodiscard]] std::span<const ClippingPlane> Planes() const noexcept {
        return planes_ ? std::span{*planes_} : std::span<const ClippingPlane>{};
    }

    /**
     * @brief Discard only where all local planes reject a fragment.
     * @details The default discards where any local plane rejects a fragment.
     */
    bool clip_intersection_{};

    /**
     * @brief Apply these planes when the material casts into a light's shadow map.
     */
    bool clip_shadows_{};

private:

    /**
     * @brief Immutable equations shared with frame snapshots and copied materials.
     */
    std::shared_ptr<const std::vector<ClippingPlane>> planes_;
};

}  // namespace XOS::Nerion
#endif
