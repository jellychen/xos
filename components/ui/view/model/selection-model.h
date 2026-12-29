/**
 * @file selection-model.h
 * @brief Track selected row identities independently of recycled views.
 */

#ifndef XOS_UI_VIEW_MODEL_SELECTION_MODEL_H
#define XOS_UI_VIEW_MODEL_SELECTION_MODEL_H

#include "common/container/inlined-vector.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>

namespace XOS::UI {

class DataModel;
using RowId = std::uint64_t;

/**
 * @brief Selection belongs to the model, never to a recycled row. IDs include zero and UINT64_MAX.
 */
class SelectionModel final {
public:

    /**
     * @brief Prevent copying of the selection model instance.
     */
    SelectionModel(const SelectionModel&) = delete;

    /**
     * @brief Disallow assignment to preserve instance identity.
     */
    SelectionModel& operator=(const SelectionModel&) = delete;

    /**
     * @brief Count selected identities across all intervals.
     * @return Number of entries in the current collection.
     */
    [[nodiscard]] std::size_t Count() const noexcept {
        return count_;
    }

    /**
     * @brief Read the current row used for keyboard navigation.
     * @return The matching row identity, or no value if unavailable.
     */
    [[nodiscard]] std::optional<RowId> Current() const noexcept {
        return current_;
    }

    /**
     * @brief Read the origin of the range selection.
     * @return The matching row identity, or no value if unavailable.
     */
    [[nodiscard]] std::optional<RowId> Anchor() const noexcept {
        return anchor_;
    }

    /**
     * @brief Check membership without expanding the selected intervals.
     * @param id Stable row identity, independent of display order.
     * @return True if the row belongs to a selected interval.
     */
    [[nodiscard]] bool Contains(RowId id) const noexcept;

    /**
     * @brief Visit selected rows in display order. Returning false stops enumeration.
     * @param visit Visitor returning false to stop enumeration.
     * @return True when enumeration completed without an early stop.
     */
    bool Visit(const std::function<bool(RowId)>& visit) const;

    /**
     * @brief Remove all selected rows and reset range navigation.
     * @return True if the request was accepted, including a valid no-op.
     */
    bool Clear();

    /**
     * @brief Make one row the current selection.
     * @param id Stable row identity, independent of display order.
     * @return True if the request was accepted, including a valid no-op.
     */
    bool Select(RowId id);

    /**
     * @brief Replace the selection with explicit row identities.
     * @param ids Stable row identities in the supplied order.
     * @return True if the request was accepted, including a valid no-op.
     */
    bool Set(std::span<const RowId> ids);

    /**
     * @brief Select the inclusive range between two row identities.
     * @param first First row identity, inclusive.
     * @param last Last row identity, inclusive.
     * @return True if the request was accepted, including a valid no-op.
     */
    bool SelectRange(RowId first, RowId last);

    /**
     * @brief Extend the selection from the current anchor to a row.
     * @param id Stable row identity, independent of display order.
     * @return True if the request was accepted, including a valid no-op.
     */
    bool Extend(RowId id);

    /**
     * @brief Invert membership of a single row.
     * @param id Stable row identity, independent of display order.
     * @return True if the request was accepted, including a valid no-op.
     */
    bool Toggle(RowId id);

    /**
     * @brief Include the complete row domain in the selection.
     * @return True if the request was accepted, including a valid no-op.
     */
    bool SelectAll();

private:

    friend class DataModel;
    friend class TreeView;

    /**
     * @brief Test whether the selection covers the entire inclusive identity range.
     * @param first First row identity, inclusive.
     * @param last Last row identity, inclusive.
     * @return True if the intervals cover every identity in the range.
     */
    [[nodiscard]] bool CoversDomain(RowId first, RowId last) const noexcept;

    /**
     * @brief Initialize the selection model with the supplied owner.
     * @param owner Owner associated with the operation.
     */
    explicit SelectionModel(DataModel& owner) : owner_(owner) {
    }

    /**
     * @brief Inclusive span of adjacent row identities. Neither endpoint is a reserved sentinel.
     */
    struct Interval {
        /**
         * @brief Smallest selected identity in this inclusive interval.
         */
        RowId low_;

        /**
         * @brief Largest selected identity in this inclusive interval.
         */
        RowId high_;

        /**
         * @brief Compare the stored values for equality.
         * @return True when both values compare equal.
         */
        bool operator==(const Interval&) const noexcept = default;
    };

    using Ranges = Common::SmallVector<Interval, 2>;
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    /**
     * @brief Reconcile the current row and range anchor with a hierarchy update.
     * @param changed Whether the previous state changed.
     * @param current Current item identity, if available.
     * @param anchor Reference point or element for positioning.
     * @return True if the operation succeeds.
     */
    bool TreeChange(bool changed, std::optional<RowId> current, std::optional<RowId> anchor);
#endif
    /**
     * @brief Merge overlapping or adjacent intervals into ordered ranges.
     * @param ranges Intervals to merge in place.
     */
    static void Normalize(Ranges& ranges);

    /**
     * @brief Publish new selection intervals and navigation state.
     * @param next Replacement state.
     * @param current Current item identity, if available.
     * @param anchor Origin used when extending the selection.
     * @return True if the request was accepted, including a valid no-op.
     */
    bool Replace(Ranges next, std::optional<RowId> current, std::optional<RowId> anchor);

    /**
     * @brief Discard selection entries that no longer belong to the model.
     * @return True if the request was accepted, including a valid no-op.
     */
    bool RetainExisting();

    /**
     * @brief Borrowed model whose row order defines selection traversal.
     */
    DataModel& owner_;

    /**
     * @brief Disjoint inclusive ranges of stable row identities.
     */
    Ranges selected_;

    /**
     * @brief Active row for keyboard navigation, empty without a current row.
     */
    std::optional<RowId> current_;

    /**
     * @brief Starting identity retained while the selection is extended.
     */
    std::optional<RowId> anchor_;

    /**
     * @brief Number of selected identities, independent of the number of intervals.
     */
    std::size_t count_ = 0;
};

}

#endif  // XOS_UI_VIEW_MODEL_SELECTION_MODEL_H
