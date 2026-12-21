/**
 * @file spot-light.h
 * @brief Show the range, cone angle and aim of a spot light.
 */

#ifndef NXR_RENDER_SCENE_HELPER_SPOT_LIGHT_H
#define NXR_RENDER_SCENE_HELPER_SPOT_LIGHT_H

#include "../../renderable/line.h"
#include "../light/spot.h"

namespace XOS::Nerion {

/**
 * @brief Show the range, cone angle and aim of a spot light.
 * @details Attach to a Scene with CreateChild<SpotLightHelper>().
 */
class SpotLightHelper final : public Line {
public:

    /**
     * @brief Create a light guide in world space.
     * @param light Weakly observed source. Call Update after changing its pose or parameters.
     * @param color Optional override. Omit to follow the light's own tint.
     */
    explicit SpotLightHelper(
        const std::shared_ptr<const SpotLight>& light,
        std::optional<Color>                    color = {});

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
     * @brief Non-owning source.
     */
    std::weak_ptr<const SpotLight> light_;
};

}  // namespace XOS::Nerion
#endif
