/**
 * @file rect-area-light.h
 * @brief Outline the rectangular emitter and indicate its front face.
 */

#ifndef NXR_RENDER_SCENE_HELPER_RECT_AREA_LIGHT_H
#define NXR_RENDER_SCENE_HELPER_RECT_AREA_LIGHT_H

#include "../../renderable/line.h"
#include "../light/rect-area.h"

namespace XOS::Nerion {

class Mesh;

/**
 * @brief Outline the rectangular emitter and indicate its front face.
 * @details Attach to a Scene with CreateChild<RectAreaLightHelper>().
 */
class RectAreaLightHelper final : public Line {
public:

    /**
     * @brief Create a light guide in world space.
     * @param light Weakly observed source. Call Update after changing its pose or parameters.
     * @param color Optional override. Omit to follow the light's own tint.
     */
    explicit RectAreaLightHelper(
        const std::shared_ptr<const RectAreaLight>& light,
        std::optional<Color>                        color = {});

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
    std::weak_ptr<const RectAreaLight> light_;

    /**
     * @brief Back-facing fill shares this guide's local transform and display tint.
     */
    std::shared_ptr<Mesh> panel_;
};

}  // namespace XOS::Nerion
#endif
