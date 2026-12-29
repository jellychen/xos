/**
 * @file color-picker-surface.h
 * @brief Draws and operates one Skia surface of a native color picker.
 */

#ifndef NXR_UI_VIEW_X_COLOR_PICKER_SURFACE_H
#define NXR_UI_VIEW_X_COLOR_PICKER_SURFACE_H

#include "../../backend/accessibility-node.h"
#include "../../backend/window-appearance.h"
#include "../base/element.h"

#include "include/core/SkShader.h"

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

    /**
     * @brief Adapt surface outlines, checkerboard and focus to the window appearance.
     * @param appearance Active window appearance.
     */
    void SetAppearance(WindowAppearance appearance) noexcept;

    /**
     * @brief Set the starting color on the leading half of the preview.
     * @param color Initial ARGB color.
     */
    void SetOriginalColor(SkColor color) noexcept;

private:

    /**
     * @brief Expose the one-dimensional channels as adjustable native ranges.
     * @return Role reported to the native accessibility bridge.
     */
    AccessibilityRole GetAccessibilityRole() const noexcept override;

    /**
     * @brief Populate the semantic description consumed by the platform accessibility bridge.
     * @param node Node being processed in the hierarchy.
     */
    void DescribeAccessibility(AccessibilityNode& node) const override;

    /**
     * @brief Apply a value change requested by assistive technology.
     * @param value Accessible range value to apply.
     * @return True if the change to accessible range value was accepted.
     */
    bool SetAccessibleRangeValue(double value) override;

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
     * @brief Clear hover feedback when the pointer no longer targets this surface.
     */
    void OnPointerLeave() noexcept override;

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
     * @brief Keep the plane's crosshair or the channel's closed hand during a drag.
     * @param position Unused pointer position in local logical pixels.
     * @param captured True while this surface owns the pointer.
     * @return Native cursor representing the current action.
     */
    [[nodiscard]] CursorKind GetDefaultCursorKindAt(SkPoint position, bool captured)
        const noexcept override;

    /**
     * @brief Read the display rectangle shared by paint and hit testing.
     * @param bounds Local control bounds.
     * @return Artwork bounds excluding room for the selection ring.
     */
    [[nodiscard]] SkRect GetTrack(const SkRect& bounds) const noexcept;

    /**
     * @brief Locate the marker using the current channel values and writing direction.
     * @param track Artwork bounds.
     * @return Marker center in local coordinates.
     */
    [[nodiscard]] SkPoint GetMarker(const SkRect& track) const noexcept;

    /**
     * @brief Determine whether the linear sliders place their minimum at the right edge.
     * @return True for a linear slider in a right-to-left view.
     */
    [[nodiscard]] bool IsReversed() const noexcept;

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
     * @brief Starting color displayed beside the current preview.
     */
    SkColor original_ = SK_ColorBLACK;

    /**
     * @brief Colors and contrast policy for outlines and focus.
     */
    WindowAppearance appearance_;

    /**
     * @brief Unit-space color ramp, shared by all marker positions for this hue or RGB.
     */
    sk_sp<SkShader> ramp_;

    /**
     * @brief Do not re-sample a grabbed marker on a stationary release.
     */
    SkPoint last_pointer_ = SkPoint::Make(0, 0);

    /**
     * @brief Distance from the pointer to the grabbed marker in logical pixels.
     */
    SkPoint grab_offset_ = SkPoint::Make(0, 0);

    /**
     * @brief Whether the pointer is over the painted marker.
     */
    bool marker_hovered_ = false;

    /**
     * @brief True between primary press and release or cancellation.
     */
    bool dragging_ = false;
};

}

#endif
