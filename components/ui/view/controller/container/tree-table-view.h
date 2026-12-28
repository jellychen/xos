#pragma once

#include "table-view.h"

namespace XOS::UI {

/** Virtual table with an outline in the first column. Disclosure and selection
 * belong to the model, so two views can share a consistent projection. */
class TreeTableView final : public TableView {
public:

    TreeTableView();
    bool SetAttribute(std::string_view name, std::string_view value) override;
    bool SetIndent(float width);
    void SetShowIcons(bool show);
    /** Passing callbacks installs a new model. Omitting both updates the attached model. */
    bool SetNodes(
        std::span<const TreeNode> nodes,
        DataModel::ReadText       read  = {},
        DataModel::WriteCells     write = {});
    bool                                     SetExpanded(RowId id, bool expanded);
    [[nodiscard]] bool                       IsExpanded(RowId id) const noexcept;
    [[nodiscard]] std::size_t                GetVisibleCount() const noexcept;
    [[nodiscard]] std::optional<RowId>       GetVisibleNode(std::size_t row) const noexcept;
    [[nodiscard]] std::optional<std::size_t> GetVisibleIndex(RowId id) const noexcept;
    [[nodiscard]] std::optional<SkRect>      GetDisclosureBounds(RowId id) const noexcept;

private:

    friend class TableView;
    bool HandleTreeKey(Cell cell, bool forward);
};
}
