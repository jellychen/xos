/**
 * @file stacked-view.h
 * @brief Declares a page stack that presents a single active child.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_CONTAINER_STACKED_VIEW_H
#define NXR_UI_VIEW_CONTROLLER_CONTAINER_STACKED_VIEW_H

#include "../../base/element-group.h"

#include <optional>

namespace XOS::UI {

/**
 * @brief Presents one direct child at a time while retaining all pages and their state.
 * @details An empty stack has no current page. The first insertion selects the new page.
 *          The current-changed event carries a decimal index or "-1" for an empty stack.
 */
class StackedView final : public ElementGroup {
public:

    /**
     * @brief Accept a declarative current index and other common properties.
     * @param name Attribute name.
     * @param value Attribute token.
     * @return True when the attribute is recognized and applied.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Present the page at the given index.
     * @param index Zero-based child index.
     * @return True when the index belongs to this stack.
     */
    bool SetCurrentIndex(std::size_t index);

    /**
     * @brief Present an existing direct child.
     * @param page Child to present.
     * @return True when the view belongs to this stack.
     */
    bool SetCurrentView(const Element& page);

    /**
     * @brief Read the current page position.
     * @return Current child index or an empty value when the stack is empty.
     */
    [[nodiscard]] std::optional<std::size_t> GetCurrentIndex() const noexcept;

    /**
     * @brief Read the currently selected child.
     * @return Shared current page, or null when the stack is empty.
     */
    [[nodiscard]] std::shared_ptr<Element> GetCurrentView() const noexcept;

    /**
     * @brief Insert a page while preserving the current child if one already exists.
     * @param index Insertion index, from zero through child count.
     * @param child Detached page to retain.
     * @return True when the page was attached.
     */
    bool InsertChild(std::size_t index, std::shared_ptr<Element> child) override;

    /**
     * @brief Reorder pages while preserving the selected child.
     * @param from Current index.
     * @param to Final index.
     * @return True when both indices are valid.
     */
    bool MoveChild(std::size_t from, std::size_t to) override;

    /**
     * @brief Remove a page and select the closest remaining page if needed.
     * @param child Direct child to remove.
     * @return Detached child, or null when the child was absent.
     */
    [[nodiscard]] std::shared_ptr<Element> RemoveChild(const Element& child) override;

private:

    /**
     * @brief Publish the current page index after all state changes are committed.
     */
    void EmitCurrentChanged();

    /**
     * @brief Zero-based position of the current page, absent for an empty stack.
     */
    std::optional<std::size_t> current_;
};

}

#endif
