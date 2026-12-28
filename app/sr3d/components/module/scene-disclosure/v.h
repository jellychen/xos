/**
 * @file v.h
 * @brief Shared rotating disclosure for the collection and scene folders.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_SCENE_DISCLOSURE_V_H
#define APP_SR3D_COMPONENTS_MODULE_SCENE_DISCLOSURE_V_H

#include "../base/base.h"
#include "app/sr3d/model/scene-entry.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Keep the turn on the glyph's frame hook. Native property animations
 * are retired when the persistent list leaves the old inspector during a rebuild.
 */
class SceneChevron final : public UI::ElementGroup {
public:

    using Clock = UI::Window::Clock;

    /** @brief Build one right-facing SVG with its initial orientation. */
    SceneChevron(SceneId id, bool expanded);
    /** @brief Start a short turn from the last displayed angle. */
    void TurnFrom(float degrees);
    /** @brief Sample the rotation and release the frame hook at the endpoint. */
    bool OnFrame(Clock::time_point now) override;

private:

    float                        start_{}, target_{};
    Clock::time_point            began_{};
    std::chrono::duration<float> duration_{};
};

/** @brief Name the rotating artwork by document identity, independent of its recycled slot. */
[[nodiscard]] std::string ArrowId(SceneId id);

/** @brief Keep a stationary button over the collection or folder arrow. */
[[nodiscard]] Node SceneDisclosure(SceneId id, Key name, bool expanded, const Click& activate);

/** @brief Continue from the last visible angle, including a reversal during a rebuild. */
void TurnDisclosure(const UI::Element& previous, UI::Element& current, bool animate);

}
#endif
