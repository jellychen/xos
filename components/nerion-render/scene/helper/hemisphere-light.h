/**
 * @file hemisphere-light.h
 * @brief Show the sky and ground colors on opposite halves of an octahedron.
 */

#ifndef NXR_RENDER_SCENE_HELPER_HEMISPHERE_LIGHT_H
#define NXR_RENDER_SCENE_HELPER_HEMISPHERE_LIGHT_H

#include "../../renderable/line.h"
#include "../light/hemisphere.h"

namespace XOS::Nerion {

/**
 * @brief Show the sky and ground colors on opposite halves of an octahedron.
 * @details Attach to a Scene with CreateChild<HemisphereLightHelper>().
 */
class HemisphereLightHelper final : public Line {
public:

    /**
     * @brief Create a light guide in world space.
     * @param light Weakly observed source. Call Update after changing its pose or parameters.
     * @param size Positive octahedron radius in scene units.
     * @param color Optional override. Omit to follow the light's own tint.
     */
    explicit HemisphereLightHelper(
        const std::shared_ptr<const HemisphereLight>& light,
        float                                         size  = 1,
        std::optional<Color>                          color = {});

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
     * @brief Non-owning source and validated octahedron radius.
     */
    std::weak_ptr<const HemisphereLight> light_;
    float                                size_;
};

}  // namespace XOS::Nerion
#endif
