/**
 * @file v.h
 * @brief Localized, passive feedback for a single dashboard light control.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_LIGHT_HINT_V_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_LIGHT_HINT_V_H

#include "../light-motion.h"
#include "app/sr3d/event/scene-changed.h"
#include "app/sr3d/model/lighting.h"
#include "components/ui/view/controller/basic/label.h"

namespace XOS::Sr3d::Detail {

/** @brief Reuse native text shaping for a viewport-clamped tool readout. */
class LightHint final : public UI::Label {
public:

    /** @brief Mount a noninteractive layer above the GPU viewport. */
    LightHint();

    /**
     * @brief Cache scene labels outside the high-frequency pointer path.
     * @param scene Localized scene projection for this window.
     */
    void SetNames(const SceneChanged& scene);

    /**
     * @brief Update only the highlighted handle and the value near the pointer.
     * @param input Current canvas hit layer.
     * @param hit Hovered or captured light control.
     * @param cursor Logical pointer position.
     * @return Cursor name, or null for the camera cursor.
     */
    const char*
    Present(UI::Element& input, const std::optional<LightFeedback>& hit, SkPoint cursor);

    /** @brief Forget hover state on camera movement, cancellation or workspace changes. */
    void Clear();

private:

    void                       OnDraw(SkCanvas& canvas, const SkRect& bounds) override;
    std::weak_ptr<UI::Element> input_;
    SkPoint                    cursor_{};
    SkPoint                    anchor_{};
    bool                       active_   = false;
    bool                       dragging_ = false;
    /**
     * @brief Translation handles already carry their own GPU highlight.
     */
    bool highlight_ = false;
    /**
     * @brief Keep the symbol caption clear of the surrounding plane controls.
     */
    bool symbol_ = false;
    /**
     * @brief Indexed by renderer light ID, independent of scene tree order.
     */
    std::array<std::string, Lighting::kLimit> names_{};
};

}
#endif
