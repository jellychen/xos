/**
 * @file segmented-control.h
 * @brief Present mutually exclusive choices as a single keyboard-navigable control.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_BASIC_SEGMENTED_CONTROL_H
#define XOS_UI_VIEW_CONTROLLER_BASIC_SEGMENTED_CONTROL_H

#include "../../base/element-group.h"

namespace XOS::UI {

/**
 * @brief Single-choice toolbar control with one keyboard tab stop.
 */
class SegmentedControl final : public ElementGroup {
public:

    /**
     * @brief Initialize the segmented control.
     */
    SegmentedControl();

    /**
     * @brief Apply a declarative property or delegate an inherited attribute to the base view.
     * @param name Attribute name from the layout declaration.
     * @param value New property value.
     * @return True if the property was recognized and accepted.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Replace the ordered entries and refresh the corresponding controls.
     * @param items Entries in display order.
     * @return True if the change to items was accepted.
     */
    bool SetItems(std::vector<std::string> items);

    /**
     * @brief Read the items.
     * @return The current items.
     */
    [[nodiscard]] std::span<const std::string> GetItems() const noexcept {
        return items_;
    }

    /**
     * @brief Update the selected index.
     * @param index Zero-based position in the collection.
     * @return True if the change to selected index was accepted.
     */
    bool SetSelectedIndex(std::size_t index);

    /**
     * @brief Read the selected index.
     * @return The matching position, or no value if unavailable.
     */
    [[nodiscard]] std::optional<std::size_t> GetSelectedIndex() const noexcept {
        return selected_;
    }

    /**
     * @brief Install the handler for selection changed.
     * @param callback Handler for subsequent notifications.
     */
    void SetOnSelectionChanged(std::function<void(std::size_t)> callback);

private:

    class Segment;

    /**
     * @brief Refresh each segment after a selection or palette change.
     * @param index Zero-based position in the collection.
     */
    void Refresh(std::size_t index);

    /**
     * @brief Entries retained in their display order.
     */
    std::vector<std::string> items_;

    /**
     * @brief Current selection used for interaction and visual feedback.
     */
    std::optional<std::size_t> selected_;

    /**
     * @brief Foreground color used for text and vector marks.
     */
    SkColor ink_ = 0xFF555C69;

    /**
     * @brief Accent color for active and selected controls.
     */
    SkColor accent_ = 0xFF2865E6;

    /**
     * @brief Selected ink used by the segmented control.
     */
    SkColor selected_ink_ = SK_ColorWHITE;

    /**
     * @brief Subscription or callback for committed state changes.
     */
    std::shared_ptr<std::function<void(std::size_t)>> changed_;
};

}

#endif  // XOS_UI_VIEW_CONTROLLER_BASIC_SEGMENTED_CONTROL_H
