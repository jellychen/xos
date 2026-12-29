/**
 * @file scroll-bar.h
 * @brief Defines a proportional, draggable vertical scrollbar.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_SCROLL_BAR_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_SCROLL_BAR_H

#include "../../base/element.h"

namespace XOS::UI {

namespace Detail {

/**
 * @brief Map scroll metrics to a thumb with a minimum target size.
 * @param track Local scrollbar bounds.
 * @param content Full content extent in logical pixels.
 * @param viewport Visible extent in logical pixels.
 * @param offset Current logical scroll position.
 * @return Thumb bounds, or an empty rectangle if the content fits.
 */
[[nodiscard]] SkRect
GetScrollThumb(const SkRect& track, double content, double viewport, double offset) noexcept;

/**
 * @brief Convert a pointer position to a fraction of the available thumb travel.
 * @param track Local scrollbar bounds.
 * @param thumb Thumb bounds returned by GetScrollThumb.
 * @param y Pointer location in logical pixels.
 * @param grab Relative position within the thumb that must stay under the pointer.
 * @return A value from zero to one, or no value when the thumb cannot move.
 */
[[nodiscard]] std::optional<double>
GetScrollFraction(const SkRect& track, const SkRect& thumb, float y, float grab) noexcept;

/**
 * @brief Paint the shared Skia track and thumb when content can scroll.
 * @param canvas Borrowed local drawing destination.
 * @param track Local track bounds.
 * @param thumb Thumb bounds returned by GetScrollThumb.
 * @param trackColor Track fill.
 * @param thumbColor Thumb fill.
 */
void PaintScrollThumb(
    SkCanvas&     canvas,
    const SkRect& track,
    const SkRect& thumb,
    SkColor       trackColor,
    SkColor       thumbColor);

}

/**
 * @brief Maps large content extents to a compact Skia scrollbar.
 */
class ScrollBar final : public Element {
public:

    /**
     * @brief Configure extent, viewport, position and colors from attributes.
     * @param name Declarative property.
     * @param value Property value.
     * @return True if accepted.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Update the scroll metrics without emitting an event.
     * @param content Logical length of the entire scrollable content.
     * @param viewport Logical length visible on screen.
     * @param offset Current logical scroll offset.
     */
    void SetMetrics(double content, double viewport, double offset) noexcept;

    /**
     * @brief Install a callback for an offset selected by dragging or clicking.
     * @param callback Owned callback receiving a double-precision logical position.
     */
    void SetOnScroll(std::function<void(double)> callback);

private:

    /**
     * @brief Identify the native accessibility role exposed by this control.
     * @return Role reported to the native accessibility bridge.
     */
    AccessibilityRole GetAccessibilityRole() const noexcept override {
        return HasAccessibilityLabel() && content_ > viewport_ ? AccessibilityRole::SCROLL_BAR
                                                               : AccessibilityRole::NONE;
    }

    /**
     * @brief Populate the semantic description consumed by the platform accessibility bridge.
     * @param node Node being processed in the hierarchy.
     */
    void DescribeAccessibility(AccessibilityNode& node) const override {
        node.value_ = content_ > viewport_ ? offset_ / (content_ - viewport_) : 0.;
    }

    /**
     * @brief Apply a value change requested by assistive technology.
     * @param fraction Fraction for accessible range value.
     * @return True if the change to accessible range value was accepted.
     */
    bool SetAccessibleRangeValue(double fraction) override;

    /**
     * @brief Convert a normalized thumb position to a scroll offset.
     * @param fraction Fraction.
     */
    void ApplyScrollFraction(double fraction);

    /**
     * @brief Return a typical scrollbar's logical dimensions.
     * @return Intrinsic logical size.
     */
    [[nodiscard]] SkSize MeasureContent() const noexcept override;

    /**
     * @brief Render track and thumb.
     * @param canvas Borrowed local canvas.
     * @param bounds Logical bounds.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Follow pointer capture and translate dragging to logical scroll position.
     * @param event Pointer event in scrollbar coordinates.
     * @return True while processing the scrollbar gesture.
     */
    bool OnPointer(const PointerEvent& event) override;

    /**
     * @brief Use the desktop arrow over the track and thumb.
     * @return Arrow cursor even inside editors or custom-cursor containers.
     */
    [[nodiscard]] CursorKind GetDefaultCursorKind() const noexcept override;

    /**
     * @brief Keep the arrow for the duration of a scrollbar gesture.
     * @param position Unused pointer position in local logical pixels.
     * @param captured Whether the scrollbar owns the pointer.
     * @return Arrow cursor.
     */
    [[nodiscard]] CursorKind GetDefaultCursorKindAt(SkPoint position, bool captured)
        const noexcept override;

    /**
     * @brief Restore resting artwork when the pointer leaves the track.
     */
    void OnPointerLeave() noexcept override;

    /**
     * @brief Fade an optional scroll highlight after the last movement.
     * @param timestamp Frame clock in the window timebase.
     * @return True while a fade needs more display ticks.
     */
    bool OnFrame(Window::Clock::time_point timestamp) override;

    /**
     * @brief Tint during wheel input, keyboard scrolling and momentum.
     */
    std::optional<SkColor> thumb_scroll_color_;

    /**
     * @brief Deadline extended by scroll updates without creating one timer per update.
     */
    Window::Clock::time_point fade_start_{};

    /**
     * @brief Scroll highlight weight before hover and drag take precedence.
     */
    float scroll_weight_ = 0;

    /**
     * @brief Full scrollable extent in logical pixels.
     */
    double content_ = 0;

    /**
     * @brief Visible extent in logical pixels.
     */
    double viewport_ = 0;

    /**
     * @brief Current logical scroll offset.
     */
    double offset_ = 0;

    /**
     * @brief Fractional grab position within the thumb, independent of estimated thumb size.
     */
    float grab_ = 0;

    /**
     * @brief True during a native primary-pointer drag.
     */
    bool dragging_ = false;

    /**
     * @brief Whether the pointer is over the interactive track.
     */
    bool thumb_hovered_ = false;

    /**
     * @brief Reveal an embedded overlay only while its viewport is hovered.
     */
    bool hover_only_ = false;

    /**
     * @brief Themeable thumb color.
     */
    SkColor thumb_color_ = SkColorSetRGB(128, 137, 158);

    /**
     * @brief Optional thumb tint for a hovered track.
     */
    std::optional<SkColor> thumb_hover_color_;

    /**
     * @brief Optional thumb tint during captured dragging.
     */
    std::optional<SkColor> thumb_drag_color_;

    /**
     * @brief Themeable track color.
     */
    SkColor track_color_ = SkColorSetRGB(231, 235, 241);

    /**
     * @brief Shared callback retained through reentrant scroll delivery.
     */
    std::shared_ptr<std::function<void(double)>> changed_;
};

}

#endif
