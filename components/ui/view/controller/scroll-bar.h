/**
 * @file scroll-bar.h
 * @brief Defines a proportional, draggable vertical scrollbar.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_SCROLL_BAR_H
#define NXR_UI_VIEW_CONTROLLER_SCROLL_BAR_H

#include "../base/element.h"

namespace XOS::UI {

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
     * @brief Return a typical scrollbar's logical dimensions.
     * @return Intrinsic logical size.
     */
    [[nodiscard]] SkSize MeasureContent() const noexcept override;

    /**
     * @brief Calculate the current thumb rectangle.
     * @param bounds Element-local track bounds.
     * @return Thumb rectangle or empty when the content fits.
     */
    [[nodiscard]] SkRect GetThumb(const SkRect& bounds) const noexcept;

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
     * @brief Themeable thumb color.
     */
    SkColor thumb_color_ = SkColorSetRGB(128, 137, 158);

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
