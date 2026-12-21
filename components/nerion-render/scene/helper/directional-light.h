/**
 * @file directional-light.h
 * @brief Draw a square facing the target and a segment to the target.
 */

#ifndef NXR_RENDER_SCENE_HELPER_DIRECTIONAL_LIGHT_H
#define NXR_RENDER_SCENE_HELPER_DIRECTIONAL_LIGHT_H

#include "../../renderable/line.h"
#include "../light/directional.h"

namespace XOS::Nerion {

/**
 * @brief Draw a square facing the target and a segment to the target.
 * @details Attach to a Scene with CreateChild<DirectionalLightHelper>().
 */
class DirectionalLightHelper final : public Line {
public:

    /**
     * @brief Create a light guide in world space.
     * @param light Weakly observed source. Call Update after changing its pose or parameters.
     * @param size Positive square half width in scene units.
     * @param color Optional override. Omit to follow the light's own tint.
     */
    explicit DirectionalLightHelper(
        const std::shared_ptr<const DirectionalLight>& light,
        float                                          size  = 1,
        std::optional<Color>                           color = {});

    /**
     * @brief Refresh the guide or clear the segments if the source expired.
     */
    void Update();

    /**
     * @brief Optional display tint. Change it before calling Update.
     */
    std::optional<Color> color_;

private:

    /**
     * @brief Non-owning source and validated square half width.
     */
    std::weak_ptr<const DirectionalLight> light_;
    float                                 size_;
};

}  // namespace XOS::Nerion
#endif
