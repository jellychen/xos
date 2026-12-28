/**
 * @file switch.h
 * @brief Declares a toggle switch with checkbox value semantics.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_SWITCH_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_SWITCH_H

#include "check-box.h"

namespace XOS::UI {

/**
 * @brief Displays the checked state as a sliding on/off indicator.
 */
class Switch final : public CheckBox {
public:

    /**
     * @brief Create an off switch with an optional caption.
     * @param text UTF-8 caption.
     */
    explicit Switch(std::string_view text = {});

    /**
     * @brief Construct a switch with an explicit logical track size.
     * @param text Caption following the track.
     * @param track Track width and height. Invalid sizes use the compact defaults.
     */
    Switch(std::string_view text, SkSize track);

    /**
     * @brief Apply a rail color, toggle animation, or an inherited checkbox attribute.
     * @param name Property name.
     * @param value Declarative attribute value.
     * @return True for a recognized valid attribute.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Enable motion on activation subject to the current system preference.
     * @param enabled True to allow short transitions with a native display clock.
     */
    void SetToggleAnimationEnabled(bool enabled) noexcept;

    /**
     * @brief Continue a rebuilt control from its last painted thumb without dispatching a change.
     * @param previous Outgoing switch representing the same setting.
     */
    void TransitionFrom(const Switch& previous);

private:

    /**
     * @brief Logical width reserved for the sliding track.
     */
    float track_width_ = 30;

    /**
     * @brief Commit activation immediately and retarget the thumb from its current position.
     */
    void Activate() override;

    /**
     * @brief Ease the indicator towards the committed value on the display clock.
     * @param from Last visible position, between zero and one.
     */
    void AnimateThumb(float from);

    /**
     * @brief Read the displayed fraction in logical start-to-end order.
     * @return Fraction between the unchecked and checked stops.
     */
    [[nodiscard]] float GetThumbPosition() const noexcept;

    /**
     * @brief Draw the switch track and position its circular thumb.
     * @param canvas Borrowed local canvas.
     * @param bounds Logical indicator area.
     */
    void DrawIndicator(SkCanvas& canvas, const SkRect& bounds) const override;

    /**
     * @brief Reserve space for both positions of the switch thumb.
     * @return Track width in logical pixels.
     */
    [[nodiscard]] float GetIndicatorWidth() const noexcept override;

    /**
     * @brief Active view-animation identity, or zero at rest.
     */
    AnimationId toggle_animation_ = 0;

    /**
     * @brief Last displayed fraction while the thumb is moving.
     */
    float thumb_position_ = 0;

    /**
     * @brief Presentation before a synchronous action replaces the control's view.
     */
    mutable std::optional<float> displayed_;

    /**
     * @brief Committed value toward which the animation is running.
     */
    bool animation_target_ = false;

    /**
     * @brief Whether activation may animate.
     */
    bool animate_ = true;

    /**
     * @brief Optional off-rail tint independent of the shared checkbox outline.
     */
    std::optional<SkColor> off_track_color_;
};

}

#endif
