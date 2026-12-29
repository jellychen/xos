/**
 * @file spin-box.h
 * @brief Declares a stepped numeric input with an integrated native text editor.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_SPIN_BOX_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_SPIN_BOX_H

#include "../../base/element-group.h"

#include <cstdint>

namespace XOS::UI {
namespace Detail {

class SpinBoxEditor;

}

/**
 * @brief Provides bounded integer or fixed-precision decimal input with native IME integration.
 * @details Edits commit on Enter, focus loss or stepping. An incomplete number is reverted.
 *          User changes emit value-changed with a double payload. Programmatic setters are silent.
 */
class SpinBox : public ElementGroup {
public:

    /**
     * @brief Create an integer stepper with the default range from zero to 99.
     */
    SpinBox();

    /**
     * @brief Disconnect the contained text editor before releasing the children.
     */
    ~SpinBox() override;

    /**
     * @brief Apply range, decimals, step, value, wrapping or a visual attribute.
     * @param name Declarative property name.
     * @param value Attribute token.
     * @return True if the property was applied.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Update both range endpoints in one operation and clamp the current value.
     * @param minimum Finite lower bound.
     * @param maximum Finite upper bound at or above minimum.
     * @return True when both values fit the configured precision and range.
     */
    bool SetRange(double minimum, double maximum);

    /**
     * @brief Set the increment for buttons and keyboard arrows.
     * @param step Positive, finite step representable at the configured precision.
     * @return True when the step is valid.
     */
    bool SetStep(double step);

    /**
     * @brief Set the value, rounding to the current precision and clamping to the active range.
     * @param value Finite numeric value.
     * @return True when the value fits the supported representation.
     */
    bool SetValue(double value);

    /**
     * @brief Read the committed numeric value.
     * @return Value at the currently configured precision.
     */
    [[nodiscard]] double GetValue() const noexcept;

    /**
     * @brief Requantize the value, range and step at the requested precision.
     * @param decimals Fractional digit count from zero to nine.
     * @return True when the current state fits the requested precision.
     */
    bool SetDecimals(unsigned decimals);

    /**
     * @brief Set the action taken when stepping from either endpoint.
     * @param wrapping True to move to the other endpoint.
     */
    void SetWrapping(bool wrapping) noexcept;

    /**
     * @brief Reject application children because this control owns its editor and button rail.
     * @param index Unused insertion position.
     * @param child Unused application child.
     * @return False because the composite has a fixed structure.
     */
    bool InsertChild(std::size_t index, std::shared_ptr<Element> child) final;

    /**
     * @brief Keep the editor and buttons in their internal order.
     * @param from Unused starting position.
     * @param to Unused final position.
     * @return False because the composite has a fixed structure.
     */
    bool MoveChild(std::size_t from, std::size_t to) final;

    /**
     * @brief Protect the internal editor and button rail from external removal.
     * @param child Internal child requested for removal.
     * @return Null because the composite has a fixed structure.
     */
    [[nodiscard]] std::shared_ptr<Element> RemoveChild(const Element& child) final;

protected:

    /**
     * @brief Create a stepper with a specific initial fractional precision.
     * @param decimals Fractional digit count used by the derived component.
     */
    explicit SpinBox(unsigned decimals);

private:

    friend class Detail::SpinBoxEditor;

    /**
     * @brief Assign a checked range and bring the value into it.
     * @param minimum Lower endpoint in fixed decimal units.
     * @param maximum Upper endpoint in fixed decimal units.
     * @return True when the endpoints are ordered and representable.
     */
    bool SetRangeUnits(std::int64_t minimum, std::int64_t maximum);

    /**
     * @brief Commit a value and synchronize the editor before any notification.
     * @param units Requested value in fixed decimal units.
     * @param notify True for edits and steps initiated by the user.
     */
    void ApplyValue(std::int64_t units, bool notify);

    /**
     * @brief Commit the current draft or restore the last valid value.
     */
    void CommitEditor();

    /**
     * @brief Replace the draft with the formatted committed value when necessary.
     */
    void RefreshEditor();

    /**
     * @brief Step from the current draft or last committed value.
     * @param direction Positive for increment or negative for decrement.
     */
    void Step(int direction);

    /**
     * @brief Paint the up and down controls in the reserved rail.
     * @param canvas Borrowed Skia canvas.
     * @param bounds Local composite bounds.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) final;

    /**
     * @brief Resolve the single outer outline of the complete editor and rail.
     * @return The normal or keyboard-focused outline.
     */
    [[nodiscard]] Detail::PaintBorderStyle GetPaintBorder() const noexcept override;

    /**
     * @brief Report the default cursor used to enable region-specific hit testing.
     * @return The component's default native cursor.
     */
    [[nodiscard]] CursorKind GetDefaultCursorKind() const noexcept override;

    /**
     * @brief Match the cursor to the interactive region and its current gesture.
     * @param position Pointer in local logical pixels.
     * @param captured True during a captured press or drag.
     * @return Native cursor, or AUTO to inherit outside the active region.
     */
    [[nodiscard]] CursorKind GetDefaultCursorKindAt(SkPoint position, bool captured)
        const noexcept override;

    /**
     * @brief Capture or release arrow-button input without stealing field selections.
     * @param event Pointer input in local coordinates.
     * @return True for arrow button interactions.
     */
    bool OnPointer(const PointerEvent& event) final;

    /**
     * @brief Keep the editor focused when a step button is pressed.
     * @return Borrowed internal editor for pointer focus.
     */
    [[nodiscard]] Element* GetPointerFocusTarget() noexcept final;

    /**
     * @brief Editor retaining native IME, clipboard and selection behavior.
     */
    std::shared_ptr<Detail::SpinBoxEditor> editor_;

    /**
     * @brief Passive Yoga child reserving space for the two Skia buttons.
     */
    std::shared_ptr<Element> rail_;

    /**
     * @brief Minimum valid coefficient at the current decimal precision.
     */
    std::int64_t minimum_ = 0;

    /**
     * @brief Maximum valid coefficient at the current decimal precision.
     */
    std::int64_t maximum_ = 99;

    /**
     * @brief Positive increment at the current decimal precision.
     */
    std::int64_t step_ = 1;

    /**
     * @brief Committed value in fixed-point units.
     */
    std::int64_t value_ = 0;

    /**
     * @brief Fractional digits in the displayed value.
     */
    unsigned decimals_ = 0;

    /**
     * @brief Up or down button under capture, represented by its step direction.
     */
    int pressed_ = 0;

    /**
     * @brief True while the captured pointer is still over the pressed button.
     */
    bool armed_ = false;

    /**
     * @brief Whether the nested numeric editor currently receives keyboard input.
     */
    bool editor_focused_ = false;

    /**
     * @brief True when stepping at an endpoint wraps to the other endpoint.
     */
    bool wrapping_ = false;

    /**
     * @brief Background color of the step controls.
     */
    SkColor rail_color_ = SkColorSetRGB(235, 240, 247);

    /**
     * @brief Color of the up and down arrows.
     */
    SkColor arrow_color_ = SkColorSetRGB(46, 69, 102);

    /**
     * @brief Background color while an arrow is pressed.
     */
    SkColor pressed_color_ = SkColorSetRGB(192, 215, 249);

    /**
     * @brief Outline tint for the entire focused control.
     */
    SkColor focus_ring_color_ = SkColorSetRGB(23, 104, 209);
};

}

#endif
