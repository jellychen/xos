/**
 * @file tree-table-view.h
 * @brief Align expandable tree nodes with the visible columns of a virtual table.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_CONTAINER_TREE_TABLE_VIEW_H
#define XOS_UI_VIEW_CONTROLLER_CONTAINER_TREE_TABLE_VIEW_H

#include "table-view.h"

namespace XOS::UI {

/**
 * @brief Virtual table with an outline in the first column. Disclosure and selection
 * belong to the model, so two views can share a consistent projection.
 */
class TreeTableView final : public TableView {
public:

    /**
     * @brief Initialize the tree table view.
     */
    TreeTableView();

    /**
     * @brief Apply a declarative property or delegate an inherited attribute to the base view.
     * @param name Attribute name from the layout declaration.
     * @param value New property value.
     * @return True if the property was recognized and accepted.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Update the indent.
     * @param width Horizontal extent in the target coordinate space.
     * @return True if the change to indent was accepted.
     */
    bool SetIndent(float width);

    /**
     * @brief Update the show icons.
     * @param show Show for show icons.
     */
    void SetShowIcons(bool show);

    /**
     * @brief Passing callbacks installs a new model. Omitting both updates the attached model.
     * @param nodes Nodes in traversal order.
     * @param read Read for nodes.
     * @param write Write for nodes.
     * @return True if the change to nodes was accepted.
     */
    bool SetNodes(
        std::span<const TreeNode> nodes,
        DataModel::ReadText       read  = {},
        DataModel::WriteCells     write = {});

    /**
     * @brief Update the expanded.
     * @param id Stable row identity, independent of display order.
     * @param expanded Expanded for expanded.
     * @return True if the change to expanded was accepted.
     */
    bool SetExpanded(RowId id, bool expanded);

    /**
     * @brief Check whether the tree table view is expanded.
     * @param id Stable row identity, independent of display order.
     * @return True when the node exposes its children.
     */
    [[nodiscard]] bool IsExpanded(RowId id) const noexcept;

    /**
     * @brief Read the visible count.
     * @return The current visible count.
     */
    [[nodiscard]] std::size_t GetVisibleCount() const noexcept;

    /**
     * @brief Resolve a visible row to its hierarchy entry.
     * @param row Zero-based row position.
     * @return The matching row identity, or no value if unavailable.
     */
    [[nodiscard]] std::optional<RowId> GetVisibleNode(std::size_t row) const noexcept;

    /**
     * @brief Find the current visible position of a hierarchy entry.
     * @param id Stable row identity, independent of display order.
     * @return The matching position, or no value if unavailable.
     */
    [[nodiscard]] std::optional<std::size_t> GetVisibleIndex(RowId id) const noexcept;

    /**
     * @brief Locate the expand or collapse affordance for a tree row.
     * @param id Stable row identity, independent of display order.
     * @return The matching value, or no value if unavailable.
     */
    [[nodiscard]] std::optional<SkRect> GetDisclosureBounds(RowId id) const noexcept;

private:

    friend class TableView;

    /**
     * @brief Map a keyboard command to navigation or disclosure in the tree.
     * @param cell Row identity and column position.
     * @param forward True to search toward increasing indices.
     * @return True if the event was handled.
     */
    bool HandleTreeKey(Cell cell, bool forward);
};
}

#endif  // XOS_UI_VIEW_CONTROLLER_CONTAINER_TREE_TABLE_VIEW_H
