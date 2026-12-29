/**
 * @file carousel.h
 * @brief Declares an interactive carousel of retained views.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_CONTAINER_CAROUSEL_H
#define NXR_UI_VIEW_CONTROLLER_CONTAINER_CAROUSEL_H

#include "carousel-options.h"

#include "../../base/element-group.h"

#include <array>
#include <functional>
#include <optional>

namespace XOS::UI {

class Button;

/**
 * @brief Displays arbitrary child content in a clipped, animated viewport.
 * @details Set a nonzero viewport size. GetSlide and GetSlideCount expose the logical pages
 *          independently of the internal wrappers and navigation in the element tree.
 */
class Carousel final : public ElementGroup {
public:

    /**
     * @brief Receives the new and previous zero-based selection after it changes.
     */
    using SelectionChanged =
        std::function<void(std::optional<std::size_t>, std::optional<std::size_t>)>;

    /**
     * @brief Create an empty carousel with centered page indicators.
     */
    Carousel();

    /**
     * @brief Configure playback, motion, input and presentation.
     * @param options Validated carousel configuration.
     * @return True if configuration was applied.
     */
    bool SetOptions(const CarouselOptions& options);

    /**
     * @brief Read current carousel configuration.
     * @return Borrowed configuration valid until the carousel is changed.
     */
    [[nodiscard]] const CarouselOptions& GetOptions() const noexcept;

    /**
     * @brief Accept carousel configuration from XML or theme bindings.
     * @param name Attribute name.
     * @param value Attribute value.
     * @return True when the property was applied.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Set the callback for selection changes from all sources.
     * @param callback Receiver or an empty callback to clear it.
     */
    void SetOnCurrentChanged(SelectionChanged callback);

    /**
     * @brief Select a page by index.
     * @param index Zero-based page index.
     * @param animate True to use the configured transition while hosted and visible.
     * @return True if the index can be selected.
     */
    bool To(std::size_t index, bool animate = true);

    /**
     * @brief Select the preceding page.
     * @return True if the selection changed.
     */
    bool Prev();

    /**
     * @brief Select the following page.
     * @return True if the selection changed.
     */
    bool Next();

    /**
     * @brief Read the requested selection while a transition is running.
     * @return Zero-based selection or no value for an empty carousel.
     */
    [[nodiscard]] std::optional<std::size_t> GetCurrentIndex() const noexcept;

    /**
     * @brief Count the retained pages.
     * @return Number of logical pages.
     */
    [[nodiscard]] std::size_t GetSlideCount() const noexcept;

    /**
     * @brief Retrieve the original child attached at an index.
     * @param index Zero-based page index.
     * @return Shared slide content or null for an invalid index.
     */
    [[nodiscard]] std::shared_ptr<Element> GetSlide(std::size_t index) const noexcept;

    /**
     * @brief Insert a page without changing the selected child identity.
     * @param index Zero-based insertion point, through the number of slides.
     * @param child Detached content of the new page.
     * @return True if the new page was attached.
     */
    bool InsertChild(std::size_t index, std::shared_ptr<Element> child) override;

    /**
     * @brief Move the page and preserve the selected child when possible.
     * @param from Original logical index.
     * @param to Final logical index.
     * @return True if both indices were valid.
     */
    bool MoveChild(std::size_t from, std::size_t to) override;

    /**
     * @brief Remove the supplied original slide content.
     * @param child Direct slide content or its backing wrapper.
     * @return Detached original content or null.
     */
    [[nodiscard]] std::shared_ptr<Element> RemoveChild(const Element& child) override;

private:

    /**
     * @brief Recompute the viewport and slide geometry after layout.
     */
    void OnLayout() override;

    /**
     * @brief Resolve the next frame of motion or the next autoplay deadline.
     * @param now Now.
     * @return True when another animation frame is needed.
     */
    bool OnFrame(Window::Clock::time_point now) override;

    /**
     * @brief Handle a pointer sequence that passive descendants leave available.
     * @param event Input or control event being dispatched.
     * @return True if the control handled the pointer event.
     */
    bool OnPointer(const PointerEvent& event) override;

    /**
     * @brief Resume idle autoplay when the hover path leaves the carousel.
     */
    void OnPointerLeave() noexcept override;

    /**
     * @brief Show a grab cursor over passive draggable content.
     * @return The current default cursor kind.
     */
    [[nodiscard]] CursorKind GetDefaultCursorKind() const noexcept override;

    /**
     * @brief Choose whether the carousel itself participates in tab navigation.
     * @return True if the control is eligible for keyboard focus.
     */
    [[nodiscard]] bool AcceptsFocus() const noexcept override;

    /**
     * @brief Handle navigation keys on the carousel itself.
     * @param event Input or control event being dispatched.
     * @return True if the input was consumed.
     */
    bool OnTextInput(const TextInputEvent& event) override;

    /**
     * @brief Apply one portable keyboard navigation command.
     * @param command Command associated with this action.
     * @return True if the event was handled.
     */
    bool HandleCommand(TextCommand command);

    /**
     * @brief Return the highest selectable starting index for the current layout.
     * @return Final page index for the current item count.
     */
    [[nodiscard]] std::size_t LastIndex() const noexcept;

    /**
     * @brief Return the relative selection or no value at a nonlooping edge.
     * @param direction Direction of traversal.
     * @return The matching position, or no value if unavailable.
     */
    [[nodiscard]] std::optional<std::size_t> Adjacent(int direction) const noexcept;

    /**
     * @brief Select the nearest occurrence in the requested direction.
     * @param direction Direction of traversal.
     * @return True if the operation succeeds.
     */
    bool Step(int direction);

    /**
     * @brief Normalize a signed track coordinate to an index in the current model.
     * @param index Zero-based position in the collection.
     * @return Index adjusted for circular navigation.
     */
    [[nodiscard]] std::size_t Wrap(std::int64_t index) const noexcept;

    /**
     * @brief Return how far adjacent slides are spaced along the main axis.
     * @return Distance between successive item origins.
     */
    [[nodiscard]] double Pitch() const noexcept;

    /**
     * @brief Compute the logical main-axis size of an individual page.
     * @return Length of one page along the scrolling axis.
     */
    [[nodiscard]] double SlideExtent() const noexcept;

    /**
     * @brief Read the current main-axis viewport width or height.
     * @return Length of the content along the layout axis.
     */
    [[nodiscard]] double Extent() const noexcept;

    /**
     * @brief Map a logical pointer to the carousel's main axis.
     * @param event Input or control event being dispatched.
     * @return Pointer coordinate along the scrolling axis.
     */
    [[nodiscard]] double PointerAxis(const PointerEvent& event) const noexcept;

    /**
     * @brief Start or retarget a transition at an explicitly chosen track coordinate.
     * @param index Zero-based position in the collection.
     * @param destination Destination.
     * @param animate Animate.
     */
    void Select(std::size_t index, double destination, bool animate);

    /**
     * @brief Update the baseline after inserting, moving or removing a slide.
     * @param previous State before the update.
     * @param selectedRemoved Selected removed.
     */
    void ResetPages(std::optional<std::size_t> previous, bool selectedRemoved = false);

    /**
     * @brief Position only the intersecting pages and retire those leaving the viewport.
     */
    void RefreshSlides();

    /**
     * @brief Rebuild only the finite set of accessible navigation controls.
     * @param restyle Restyle.
     */
    void RefreshNavigation(bool restyle);

    /**
     * @brief Update navigation geometry for the configured axis and indicator edge.
     */
    void LayoutNavigation();

    /**
     * @brief Deliver the standard DOM event and the typed callback.
     * @param previous State before the update.
     */
    void NotifySelection(std::optional<std::size_t> previous);

    /**
     * @brief Rearm the next idle playback interval.
     */
    void Rearm() noexcept;

    /**
     * @brief Current public configuration.
     */
    CarouselOptions options_;

    /**
     * @brief Previous page button.
     */
    std::shared_ptr<Button> previous_button_;

    /**
     * @brief Next page button.
     */
    std::shared_ptr<Button> next_button_;

    /**
     * @brief Compact indicator rail, kept above the slide wrappers.
     */
    std::shared_ptr<ElementGroup> dots_;

    /**
     * @brief Logical page index bound to the first retained indicator button.
     */
    std::size_t first_dot_ = 0;

    /**
     * @brief Indicator slot styled as selected, absent when the rail is hidden.
     */
    std::optional<std::size_t> selected_dot_;

    /**
     * @brief Currently selected page, absent when the carousel is empty.
     */
    std::optional<std::size_t> current_;

    /**
     * @brief Retained callback snapshot, safe to replace from inside a delivery.
     */
    std::shared_ptr<SelectionChanged> on_changed_;

    /**
     * @brief Visible wrappers from the latest pose, retained through pointer cancellation.
     */
    std::array<std::shared_ptr<Element>, 36> presented_{};

    /**
     * @brief Number of valid wrappers in the current pose.
     */
    std::size_t presented_count_ = 0;

    /**
     * @brief Most recently calculated logical content box, including its local inset.
     */
    SkRect viewport_ = SkRect::MakeEmpty();

    /**
     * @brief Fractional track position in units of pages.
     */
    double position_ = 0;

    /**
     * @brief Track position at the start of the active transition.
     */
    double start_position_ = 0;

    /**
     * @brief Destination on the unwrapped track.
     */
    double destination_ = 0;

    /**
     * @brief Source of a direct crossfade when skipping past intermediate pages.
     */
    std::optional<std::size_t> fade_source_;

    /**
     * @brief Progress of the direct crossfade, or zero before the active transition.
     */
    double fade_progress_ = 0;

    /**
     * @brief Start of the transition on the native frame clock.
     */
    std::optional<Window::Clock::time_point> transition_start_;

    /**
     * @brief Earliest automatic page change.
     */
    std::optional<Window::Clock::time_point> autoplay_due_;

    /**
     * @brief End of the delay before a new wheel step is accepted.
     */
    Window::Clock::time_point wheel_ready_{};

    /**
     * @brief Main-axis pointer coordinate where a drag began.
     */
    std::optional<double> drag_anchor_;

    /**
     * @brief Track position at pointer down.
     */
    double drag_origin_ = 0;

    /**
     * @brief Main-axis point from the preceding drag sample.
     */
    double drag_last_axis_ = 0;

    /**
     * @brief Smoothed pointer speed in logical pixels per second.
     */
    double drag_speed_ = 0;

    /**
     * @brief Timestamp of the last drag sample.
     */
    Window::Clock::time_point drag_sample_{};

    /**
     * @brief True once pointer movement has exceeded the drag threshold.
     */
    bool dragging_ = false;

    /**
     * @brief Latest focused descendant or the carousel itself, while attached.
     */
    std::weak_ptr<Element> focused_;
};

}

#endif
