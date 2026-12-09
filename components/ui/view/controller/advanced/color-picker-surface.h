/**
 * @file color-picker-surface.h
 * @brief Draws and operates one Skia surface of a native color picker.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_COLOR_PICKER_SURFACE_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_COLOR_PICKER_SURFACE_H

#include "view/base/element.h"

#include <array>

namespace XOS::UI::Detail {

/**
 * @brief An HSV plane, channel strip, or alpha-composited preview.
 */
class ColorPickerSurface final : public Element {
public:

    /**
     * @brief Determines the channels edited or shown by this surface.
     */
    enum class Kind {
        /**
         * @brief Saturation on X and brightness decreasing down Y.
         */
        PLANE,
        /**
         * @brief Hue increasing from left to right.
         */
        HUE,
        /**
         * @brief Opacity increasing from left to right.
         */
        OPACITY,
        /**
         * @brief Read-only preview of the composed color.
         */
        PREVIEW,
    };

    /**
     * @brief Receive channel fractions or saturation and brightness for the plane.
     */
    using ChangeHandler = std::function<void(float, float)>;

    /**
     * @brief Create a fixed-role color control.
     * @param kind Channels represented by this instance.
     * @param changed Owned handler called by pointer or keyboard edits.
     */
    explicit ColorPickerSurface(Kind kind, ChangeHandler changed = {});

    /**
     * @brief Sync the painted controls to the shared picker model.
     * @param hsv Hue in degrees, followed by saturation and value in [0, 1].
     * @param color Resolved ARGB color.
     */
    void SetChannels(const std::array<float, 3>& hsv, SkColor color) noexcept;

private:

    /**
     * @brief Paint the gradient and its visible selection marker.
     * @param canvas Destination canvas.
     * @param bounds Local drawing bounds.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Start, update or release a local selection gesture.
     * @param event Pointer event in local coordinates.
     * @return True when the gesture was handled.
     */
    bool OnPointer(const PointerEvent& event) override;

    /**
     * @brief Step selection with arrow keys while focused.
     * @param event Portable native input event.
     * @return True when the hardware command adjusted a channel.
     */
    bool OnTextInput(const TextInputEvent& event) override;

    /**
     * @brief Include interactive surfaces in keyboard traversal.
     * @return True when the surface edits a channel.
     */
    [[nodiscard]] bool AcceptsFocus() const noexcept override;

    /**
     * @brief Repaint the focus indicator after keyboard focus moves.
     * @param focused True while this surface receives keyboard input.
     */
    void OnFocusChanged(bool focused) override;

    /**
     * @brief Advertise a picking cursor over the two-dimensional plane.
     * @return Cursor for the current control role.
     */
    [[nodiscard]] CursorKind GetDefaultCursorKind() const noexcept override;

    /**
     * @brief Read the display rectangle shared by paint and hit testing.
     * @param bounds Local control bounds.
     * @return Artwork bounds excluding room for the selection ring.
     */
    [[nodiscard]] SkRect GetTrack(const SkRect& bounds) const noexcept;

    /**
     * @brief Selector or preview role.
     */
    Kind kind_;

    /**
     * @brief Callback applying edited channel fractions.
     */
    ChangeHandler changed_;

    /**
     * @brief Current hue, saturation and value in the display coordinate space.
     */
    std::array<float, 3> hsv_{};

    /**
     * @brief Resolved color including opacity.
     */
    SkColor color_ = SK_ColorBLACK;

    /**
     * @brief True between primary press and release or cancellation.
     */
    bool dragging_ = false;
};

}

#endif
