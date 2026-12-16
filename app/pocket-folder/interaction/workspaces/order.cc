/**
 * @file order.cc
 * @brief Keeps keyboard traversal, filtering and grid order consistent.
 */

#include "order.h"
#include <algorithm>

namespace XOS::PocketFolder {

/**
 * @brief Give the workspace name the remaining width after reserving compact metadata columns.
 * @param cell Header or data cell in a horizontal row.
 * @param column Column determining the shared width and localized minimum.
 */
void SizeWorkspaceCell(UI::Element& cell, WorkspaceOrder column) {
    if (column == WorkspaceOrder::NAME) {
        Grow(cell);
        return;
    }

    /*
     * Header and data rows have identical padding. Preserve room for the sort arrow,
     * the change mark and the trailing menu even at the minimum window width.
     */
    const bool english = Language() == "en";
    cell.SetAttribute("flex-shrink", "0");
    switch (column) {
    case WorkspaceOrder::CHANGES:
        Style(
            cell,
            {
                {    "width",                 "12%"},
                {"min-width", english ? "49" : "46"}
        });
        break;
    case WorkspaceOrder::SIZE:
        Style(
            cell,
            {
                {    "width", "16%"},
                {"min-width",  "64"}
        });
        break;
    case WorkspaceOrder::VERSIONS:
        Style(
            cell,
            {
                {    "width",                 "10%"},
                {"min-width", english ? "68" : "44"}
        });
        break;
    case WorkspaceOrder::SAVED:
        Style(
            cell,
            {
                {    "width", "25%"},
                {"min-width", "116"}
        });
        break;
    case WorkspaceOrder::NAME: break;
    }
}

/**
 * @brief Create sortable header controls.
 * @param desktop Session owning the order.
 * @param headings Header row.
 */
void OrderControls(Desktop& desktop, Group& headings) {
    auto header = [&](WorkspaceOrder order, const char* key) {
        auto cell = Box(headings, 4, true);
        SizeWorkspaceCell(*cell, order);
        cell->SetAttribute("height", "28");
        cell->SetAttribute("corner-radius", "5");
        const auto* label = order == WorkspaceOrder::NAME      ? "workspaceColumn"
                            : order == WorkspaceOrder::CHANGES ? "workspaceEdits"
                                                               : key;
        Line(*cell, Text(label), 12, kQuiet);
        if (desktop.order_ == order) {
            Art(*cell, desktop.descending_ ? "icons/ArrowDown.svg" : "icons/ArrowUp.svg", 12);
        }
        auto action = RowAction(*cell, Text(key), [&desktop, order] {
            desktop.descending_ =
                desktop.order_ == order ? !desktop.descending_ : order != WorkspaceOrder::NAME;
            desktop.order_ = order;
            desktop.Refresh();
        });
        action->SetAttribute("id", std::string("sort-") + key);
    };
    header(WorkspaceOrder::NAME, "name");
    header(WorkspaceOrder::CHANGES, "editStatus");
    header(WorkspaceOrder::SIZE, "size");
    header(WorkspaceOrder::VERSIONS, "count");
    header(WorkspaceOrder::SAVED, "lastSaved");
}

/**
 * @brief Retrieve summaries once per row before comparing values.
 * @param desktop Session with the current catalog.
 * @return Ordered catalog indices and optional metadata.
 */
std::vector<WorkspaceItem> OrderedItems(Desktop& desktop) {
    std::vector<WorkspaceItem> items;
    items.reserve(desktop.names_.size());
    const auto order      = desktop.order_;
    const bool descending = desktop.descending_;
    for (std::size_t i = 0; i < desktop.names_.size(); ++i) {
        Status status{};
        items.push_back({i, desktop.disk_->Describe(desktop.names_[i], status)});
    }
    auto compare = [order, descending, &desktop](
                       const WorkspaceItem& left, const WorkspaceItem& right) {
        const auto* a = left.summary_;
        const auto* b = right.summary_;
        if (order != WorkspaceOrder::NAME) {
            if (!a || !b) {
                return a && !b;
            }
            if (order == WorkspaceOrder::CHANGES && a->changed_ != b->changed_) {
                return a->changed_ == descending;
            }
            if (order == WorkspaceOrder::SIZE && a->bytes_ != b->bytes_) {
                return descending ? a->bytes_ > b->bytes_ : a->bytes_ < b->bytes_;
            }
            if (order == WorkspaceOrder::VERSIONS && a->count_ != b->count_) {
                return descending ? a->count_ > b->count_ : a->count_ < b->count_;
            }
            if (order == WorkspaceOrder::SAVED) {
                if (a->recent_.empty() || b->recent_.empty()) {
                    return !a->recent_.empty() && b->recent_.empty();
                }
                const auto first  = a->recent_.front().time_;
                const auto second = b->recent_.front().time_;
                if (first != second) {
                    return descending ? first > second : first < second;
                }
            }
        }
        const auto& first  = desktop.names_[left.index_];
        const auto& second = desktop.names_[right.index_];
        return order == WorkspaceOrder::NAME && descending ? first > second : first < second;
    };
    if (!std::is_sorted(items.begin(), items.end(), compare)) {
        std::stable_sort(items.begin(), items.end(), compare);
    }
    return items;
}

}  // namespace XOS::PocketFolder
