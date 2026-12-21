/**
 * @file point-light.h
 * @brief Display the position of a point light as a wire sphere.
 */

#ifndef NXR_RENDER_SCENE_HELPER_POINT_LIGHT_H
#define NXR_RENDER_SCENE_HELPER_POINT_LIGHT_H

#include "../../renderable/line.h"
#include "../light/point.h"

namespace XOS::Nerion {

/**
 * @brief Display the position of a point light as a wire sphere.
 * @details Attach to a Scene with CreateChild<PointLightHelper>().
 */
class PointLightHelper final : public Line {
public:

    /**
     * @brief Create a light guide in world space.
     * @param light Weakly observed source. Call Update after changing its pose or parameters.
     * @param size Positive sphere radius in scene units.
     * @param color Optional override. Omit to follow the light's own tint.
     */
    explicit PointLightHelper(
        const std::shared_ptr<const PointLight>& light,
        float                                    size  = 1,
        std::optional<Color>                     color = {});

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
     * @brief Non-owning source and validated sphere radius.
     */
    std::weak_ptr<const PointLight> light_;
    float                           size_;
};

}  // namespace XOS::Nerion
#endif
