#pragma once

#include "common/container/inlined-vector.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>

namespace XOS::UI {

class DataModel;
using RowId = std::uint64_t;

/** Selection belongs to the model, never to a recycled row. IDs include zero and UINT64_MAX. */
class SelectionModel final {
public:

    SelectionModel(const SelectionModel&)            = delete;
    SelectionModel& operator=(const SelectionModel&) = delete;

    [[nodiscard]] std::size_t Count() const noexcept {
        return count_;
    }

    [[nodiscard]] std::optional<RowId> Current() const noexcept {
        return current_;
    }

    [[nodiscard]] std::optional<RowId> Anchor() const noexcept {
        return anchor_;
    }

    [[nodiscard]] bool Contains(RowId id) const noexcept;
    /** Visit selected rows in display order. Returning false stops enumeration. */
    bool Visit(const std::function<bool(RowId)>& visit) const;

    bool Clear();
    bool Select(RowId id);
    bool Set(std::span<const RowId> ids);
    bool SelectRange(RowId first, RowId last);
    bool Extend(RowId id);
    bool Toggle(RowId id);
    bool SelectAll();

private:

    friend class DataModel;
    friend class TreeView;
    [[nodiscard]] bool CoversDomain(RowId first, RowId last) const noexcept;

    explicit SelectionModel(DataModel& owner) : owner_(owner) {
    }

    struct Interval {
        RowId low_, high_;
        bool  operator==(const Interval&) const noexcept = default;
    };

    using Ranges = Common::SmallVector<Interval, 2>;
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    bool TreeChange(bool changed, std::optional<RowId> current, std::optional<RowId> anchor);
#endif
    static void Normalize(Ranges& ranges);
    bool        Replace(Ranges next, std::optional<RowId> current, std::optional<RowId> anchor);
    bool        RetainExisting();
    DataModel&  owner_;
    Ranges      selected_;
    std::optional<RowId> current_, anchor_;
    std::size_t          count_ = 0;
};

}
