/**
 * @file breadcrumb.h
 * @brief Display an ordered path with keyboard navigation and overflow handling.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_BASIC_BREADCRUMB_H
#define XOS_UI_VIEW_CONTROLLER_BASIC_BREADCRUMB_H

#include "../../base/element-group.h"

namespace XOS::UI {

/**
 * @brief Ancestor links with a non-interactive current location and optional overflow menu.
 */
class Breadcrumb final : public ElementGroup {
public:

    /**
     * @brief Initialize the breadcrumb.
     */
    Breadcrumb();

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
     * @brief Limit the breadcrumb entries shown before overflow is needed.
     * @param count Number of entries in the range.
     * @return True if the change to max visible was accepted.
     */
    bool SetMaxVisible(std::size_t count);

    /**
     * @brief Install the handler for navigate.
     * @param callback Handler for subsequent notifications.
     */
    void SetOnNavigate(std::function<void(std::size_t)> callback);

private:

    /**
     * @brief Recreate the path segments for the current location.
     */
    void Rebuild();

    /**
     * @brief Request a new location through the breadcrumb callback.
     * @param index Zero-based position in the collection.
     */
    void Navigate(std::size_t index);

    /**
     * @brief Synchronize the preview colors with the selected value.
     */
    void UpdateColors();

    /**
     * @brief Entries retained in their display order.
     */
    std::vector<std::string> items_;

    /**
     * @brief Max visible used by the breadcrumb.
     */
    std::size_t max_visible_ = 4;

    /**
     * @brief Foreground color used for text and vector marks.
     */
    SkColor ink_ = 0xFF636977;

    /**
     * @brief Active entry used for subsequent navigation.
     */
    SkColor current_ = 0xFF20242D;

    /**
     * @brief Shared navigate retained while the breadcrumb needs it.
     */
    std::shared_ptr<std::function<void(std::size_t)>> navigate_;
};

}

#endif  // XOS_UI_VIEW_CONTROLLER_BASIC_BREADCRUMB_H
