/**
 * @file split-view.h
 * @brief Declares a resizable multi-pane desktop container.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_CONTAINER_SPLIT_VIEW_H
#define NXR_UI_VIEW_CONTROLLER_CONTAINER_SPLIT_VIEW_H

#include "split-pane.h"

#include <optional>

namespace XOS::UI {

/**
 * @brief Arranges SplitPane children around interactive dividers.
 * @details Pane indices follow tree order. A divider belongs to the visible pane preceding it.
 *          A divider-moved event carries that pane's index as a decimal string.
 */
class SplitView final : public ElementGroup {
public:

    /**
     * @brief Specifies the axis on which to place panes.
     */
    enum class Orientation {
        /**
         * @brief Arrange panes side by side.
         */
        HORIZONTAL,

        /**
         * @brief Arrange panes one above another.
         */
        VERTICAL,
    };

    /**
     * @brief Create a horizontal split with six logical pixels between panes.
     */
    SplitView();

    /**
     * @brief Apply orientation, divider styling or a common view property.
     * @param name Declarative property name.
     * @param value Attribute token.
     * @return True when the property is valid.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Change the split axis and end any active divider gesture.
     * @param orientation New split axis.
     */
    void SetOrientation(Orientation orientation);

    /**
     * @brief Configure the divider's paint and hit-test width.
     * @param size Logical pixels in the range from 1 through 64.
     * @return True when the size is valid.
     */
    bool SetDividerSize(float size);

    /**
     * @brief Inspect a divider after Yoga has laid out the panes.
     * @param index Index of the preceding visible pane in tree order.
     * @return Divider rectangle in SplitView coordinates, or an empty rectangle.
     */
    [[nodiscard]] SkRect GetDividerBounds(std::size_t index) const noexcept;

    /**
     * @brief Insert a detached SplitPane.
     * @param index Child insertion point.
     * @param child Detached pane.
     * @return True when attached.
     */
    bool InsertChild(std::size_t index, std::shared_ptr<Element> child) override;

    /**
     * @brief Move an existing pane and reset the selected divider if the order changes.
     * @param from Current pane index.
     * @param to Final pane index.
     * @return True when the indices are valid.
     */
    bool MoveChild(std::size_t from, std::size_t to) override;

    /**
     * @brief Remove a pane without retaining gesture state for its old divider.
     * @param child Direct child to remove.
     * @return Detached pane, or null if not found.
     */
    [[nodiscard]] std::shared_ptr<Element> RemoveChild(const Element& child) override;

private:

    /**
     * @brief Resolved pair of visible panes and the divider between their laid-out bounds.
     */
    struct Divider {
        /**
         * @brief Pane before the divider in tree order.
         */
        SplitPane& first_;

        /**
         * @brief Next visible pane in tree order.
         */
        SplitPane& second_;

        /**
         * @brief Local divider rectangle derived from Yoga's computed pane bounds.
         */
        SkRect bounds_;

        /**
         * @brief Coordinate sign for increasing the first pane, including right-to-left rows.
         */
        float direction_;
    };

    /**
     * @brief Find the next visible pane and derive the gap shared by painting and input.
     * @param index Preceding pane index.
     * @return Adjacent visible pair, or no divider at this position.
     */
    [[nodiscard]] std::optional<Divider> FindDivider(std::size_t index) const noexcept;

    /**
     * @brief Select the next usable divider, wrapping in tree order.
     * @param start First candidate index, inclusive.
     * @return Index of a visible divider or no value.
     */
    [[nodiscard]] std::optional<std::size_t> FindNextDivider(std::size_t start) const noexcept;

    /**
     * @brief Adjust the two adjacent weights while keeping their combined share constant.
     * @param index Index of the divider's preceding pane.
     * @param divider Laid-out panes and axis direction.
     * @param requested First pane extent in logical pixels.
     */
    void ResizeDivider(std::size_t index, const Divider& divider, float requested);

    /**
     * @brief Draw the gaps in local coordinates and highlight the keyboard or pointer target.
     * @param canvas Borrowed Skia canvas.
     * @param bounds Local split viewport.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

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
     * @brief Track one divider gesture with pointer capture.
     * @param event Pointer action in splitter coordinates.
     * @return True when the splitter consumed the gesture.
     */
    bool OnPointer(const PointerEvent& event) override;

    /**
     * @brief Include the splitter in focus traversal when it has a usable divider.
     * @return True when a divider can be selected.
     */
    [[nodiscard]] bool AcceptsFocus() const noexcept override;

    /**
     * @brief Refresh the active divider highlight after keyboard focus changes.
     * @param focused True while the splitter has keyboard focus.
     */
    void OnFocusChanged(bool focused) override;

    /**
     * @brief Support arrow resizing, Home and End, and Space to select the next divider.
     * @param event Portable keyboard event.
     * @return True when the splitter handled the key.
     */
    bool OnTextInput(const TextInputEvent& event) override;

    /**
     * @brief Current split axis.
     */
    Orientation orientation_ = Orientation::HORIZONTAL;

    /**
     * @brief Logical width of the Yoga gap used as the interactive divider.
     */
    float divider_size_ = 6;

    /**
     * @brief Background of an inactive divider.
     */
    SkColor divider_color_ = SkColorSetRGB(222, 227, 235);

    /**
     * @brief Highlight color for the keyboard or dragged divider.
     */
    SkColor active_color_ = SkColorSetRGB(43, 101, 214);

    /**
     * @brief Index of the preceding pane for the selected divider.
     */
    std::optional<std::size_t> selected_;

    /**
     * @brief Pointer displacement from the divider center at press time, in logical pixels.
     */
    float grab_offset_ = 0;

    /**
     * @brief Last processed coordinate, so a release at the same position cannot reapply a drag.
     */
    float last_position_ = 0;

    /**
     * @brief Pane identity on the far side of the captured divider.
     */
    std::weak_ptr<Element> drag_neighbor_;

    /**
     * @brief True while the splitter owns a drag gesture.
     */
    bool dragging_ = false;

    /**
     * @brief True when the splitter owns keyboard focus.
     */
    bool focused_ = false;
};

}

#endif
