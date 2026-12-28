/**
 * @file grid-view.h
 * @brief A virtual, uniform tile collection backed by the shared list model and row pool.
 */
#pragma once

#include "list-view.h"

namespace XOS::UI {

class GridView final : public ListView {
public:

    struct Viewport {
        std::size_t first_, end_, columns_;
    };

    GridView();
    bool SetAttribute(std::string_view name, std::string_view value) override;
    /** Minimum automatic column width and uniform item height in logical units. */
    bool SetItemSize(float width, float height);
    bool SetItemGap(float gap);
    /** Pass zero for adaptive columns. Fixed counts are limited to one item per device pixel. */
    bool                      SetColumns(std::size_t columns);
    [[nodiscard]] std::size_t GetColumnCount() const noexcept;
    /** Half-open visible range, excluding the one-line reuse buffer on each side. */
    [[nodiscard]] Viewport                   GetViewport() const noexcept;
    [[nodiscard]] std::optional<std::size_t> ItemAt(SkPoint point) const noexcept;
    /** Visible part of an item in local logical coordinates, empty outside the viewport. */
    [[nodiscard]] SkRect GetItemBounds(std::size_t index) const noexcept;
    bool                 RevealItem(RowId id);
};

}
