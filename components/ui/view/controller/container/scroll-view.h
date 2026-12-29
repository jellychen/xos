/**
 * @file scroll-view.h
 * @brief Declares a clipped vertical scrolling flex container.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_CONTAINER_SCROLL_VIEW_H
#define NXR_UI_VIEW_CONTROLLER_CONTAINER_SCROLL_VIEW_H

#include "../../base/element-group.h"
#include "scroll-motion.h"

namespace XOS::UI {

class ScrollBar;

/**
 * @brief Displays a scrollable column of Yoga children in a clipped viewport.
 */
class ScrollView : public ElementGroup {
public:

    /**
     * @brief Use Yoga's scroll overflow mode for the content column.
     */
    ScrollView();

    /**
     * @brief Disconnect the internal scrollbar before destroying this container.
     */
    ~ScrollView() override;

    /**
     * @brief Accept scroll-y in logical pixels and inherited view properties.
     * @param name Declarative property name.
     * @param value Attribute token.
     * @return True for a valid recognized property.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Insert a scrolling child behind the scrollbar overlay.
     * @param index Index in the scroll content.
     * @param child Detached child.
     * @return True for a valid attachment.
     */
    bool InsertChild(std::size_t index, std::shared_ptr<Element> child) override;

    /**
     * @brief Request a position within the scroll extent.
     * @param offset Requested distance from the start in logical pixels.
     */
    void ScrollTo(float offset) noexcept;

    /**
     * @brief Enable wheel damping and native trackpad momentum in this viewport.
     * @param enabled True for smooth scrolling, the default.
     */
    void SetSmoothScrolling(bool enabled) noexcept;

    /**
     * @brief Expose the current scroll position.
     * @return Effective clamped scroll offset in logical pixels.
     */
    [[nodiscard]] float GetScrollOffset() const noexcept;

protected:

    /**
     * @brief Recompute the available scroll extent after Yoga lays out children.
     */
    void OnLayout() override;

    /**
     * @brief Apply a wheel or trackpad delta when content can move further.
     * @param event Pointer event in viewport coordinates.
     * @return True when the viewport scrolled.
     */
    bool OnPointer(const PointerEvent& event) override;

    /**
     * @brief Stop ongoing motion when the viewport loses finger scroll ownership.
     */
    void OnScrollCancelled() noexcept override;

    /**
     * @brief Advance scrolling from the current native display frame.
     * @param timestamp Current display frame time.
     * @return True if another display tick is needed.
     */
    bool OnFrame(Window::Clock::time_point timestamp) override;

    /**
     * @brief Translate the visible content for drawing and hit testing.
     * @param child Direct child to position.
     * @return Logical child translation.
     */
    [[nodiscard]] SkPoint GetChildOffset(const Element& child) const noexcept override;

private:

    /**
     * @brief Clamp and apply a sampled scroll offset without interrupting motion.
     * @param offset Requested logical position.
     */
    void ApplyScrollOffset(float offset) noexcept;

    /**
     * @brief Schedule one notification for the viewport's next displayed scroll offset.
     */
    void QueueScrollNotification() noexcept;

    /**
     * @brief Overlaid scrollbar pinned to the viewport's right edge.
     */
    std::shared_ptr<ScrollBar> scrollbar_;

    /**
     * @brief True if the theme allows a scrollbar when the content overflows.
     */
    bool show_scrollbar_ = true;

    /**
     * @brief Latest requested logical scroll position.
     */
    float requested_ = 0;

    /**
     * @brief Effective position after clamping to the current content height.
     */
    float offset_ = 0;

    /**
     * @brief Distance between the beginning and end of the scroll range.
     */
    float maximum_ = 0;

    /**
     * @brief Frame-driven damping state for wheel input.
     */
    Detail::ScrollMotion scroll_motion_;

    /**
     * @brief True while a changed scroll offset is waiting for a frame notification.
     */
    bool scroll_notification_pending_ = false;
};

}

#endif
