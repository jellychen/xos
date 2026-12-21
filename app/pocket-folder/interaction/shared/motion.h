/**
 * @file motion.h
 * @brief Short transitions paced by the window's native display clock.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_SHARED_MOTION_H
#define APP_POCKET_FOLDER_INTERACTION_SHARED_MOTION_H

#include <components/ui/view/base/element.h>
#include <components/ui/view/animation/easing.h>
#include <chrono>

namespace XOS::PocketFolder {

/**
 * @brief Reveal content without moving input focus or deferring the layout.
 * @param element Newly attached content.
 * @param x Starting horizontal displacement in logical pixels.
 * @param y Starting vertical displacement in logical pixels.
 * @param alpha Initial opacity.
 */
inline void Enter(UI::Element& element, float x, float y, float alpha) {
    using namespace std::chrono_literals;
    const auto curve = UI::Easing::CubicBezier(.18, .78, .20, 1).value_or(UI::Easing::EaseOut());
    element.SetOpacity(alpha);
    if (!element.AnimateOpacity(1, 115ms, curve)) {
        element.SetOpacity(1);
    }
    if (x != 0 || y != 0) {
        element.SetTransform(SkMatrix::Translate(x, y));
        if (!element.AnimateTransform(SkMatrix::I(), 175ms, curve)) {
            element.SetTransform(SkMatrix::I());
        }
    }
}

/**
 * @brief Let a selected folder settle into its final position with a small spring.
 * @param icon Artwork only, so text and surrounding controls remain stationary.
 */
inline void LiftFolder(UI::Element& icon) {
    using namespace std::chrono_literals;
    icon.SetAttribute("transform-origin", "50% 78%");
    icon.SetTransform(SkMatrix::Scale(.945f, .945f));
    if (!icon.AnimateTransform(SkMatrix::I(), 225ms, UI::Easing::InteractiveSpring())) {
        icon.SetTransform(SkMatrix::I());
    }
}

/**
 * @brief Slide the selection surface while both segment hit targets stay fixed.
 * @param surface Indicator behind the selected glyph.
 * @param offset Remaining signed distance from the previous visible position, in points.
 */
inline void SlideMode(UI::Element& surface, float offset) {
    using namespace std::chrono_literals;

    /*
     * Use a monotone curve so neither edge of the pill overshoots its track.
     * Only the pill moves. The glyphs and browser contents stay fully opaque.
     */
    const auto curve = UI::Easing::CubicBezier(.22, .65, .27, 1).value_or(UI::Easing::EaseOut());
    surface.SetTransform(SkMatrix::Translate(offset, 0));
    if (!surface.AnimateTransform(SkMatrix::I(), 155ms, curve)) {
        surface.SetTransform(SkMatrix::I());
    }
}

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_SHARED_MOTION_H
