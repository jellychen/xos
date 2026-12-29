/**
 * @file tree-selection.h
 * @brief Stores selected tree rows as sparse preorder intervals.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_CONTAINER_TREE_SELECTION_H
#define NXR_UI_VIEW_CONTROLLER_CONTAINER_TREE_SELECTION_H

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>

namespace XOS::UI::Detail {

class TreeModel;

/**
 * @brief Tracks enabled, visible selection without allocating per row in a dense range.
 */
class TreeSelection {
public:

    /**
     * @brief Replace the selection with one preorder interval.
     * @param model Source projection.
     * @param first Inclusive preorder boundary.
     * @param end Exclusive preorder boundary.
     * @return True when the logical membership changed.
     */
    bool SetRange(const TreeModel& model, std::uint32_t first, std::uint32_t end);

    /**
     * @brief Replace the selection with a set of sorted, unique interactive positions.
     * @param points Valid positions in increasing order.
     * @return True when the stored intervals changed.
     */
    bool SetPoints(std::span<const std::uint32_t> points);
    using Intervals = std::map<std::uint32_t, std::uint32_t>;

    /**
     * @brief Half-open preorder spans. Count excludes disabled and collapsed members.
     * @param next Replacement state.
     * @param count Number of entries in the range.
     * @return True if the change to intervals was accepted.
     */
    bool SetIntervals(Intervals next, std::size_t count);

    /**
     * @brief Read the intervals.
     * @return The current intervals.
     */
    [[nodiscard]] const Intervals& GetIntervals() const noexcept {
        return ranges_;
    }

    /**
     * @brief Toggle an existing interactive position.
     * @param model Source projection.
     * @param index Enabled visible position to toggle.
     */
    void Toggle(const TreeModel& model, std::uint32_t index);

    /**
     * @brief Trim a subtree or row before changing its visibility or enabled state.
     * @param model Old projection.
     * @param first Inclusive preorder boundary.
     * @param end Exclusive preorder boundary.
     * @return True when selected items were removed.
     */
    bool Remove(const TreeModel& model, std::uint32_t first, std::uint32_t end);

    /**
     * @brief Keep surviving visible IDs after rebuilding the structural model.
     * @param previous Old projection.
     * @param next Replacement projection.
     */
    void Remap(const TreeModel& previous, const TreeModel& next);

    /**
     * @brief Return the number of selected interactive rows.
     * @return Selected count independent of viewport size.
     */
    [[nodiscard]] std::size_t Count() const noexcept;

    /**
     * @brief Query interval membership for a node already known to be visible and enabled.
     * @param index Preorder position.
     * @return True when the node is selected.
     */
    [[nodiscard]] bool Contains(std::uint32_t index) const noexcept;

    /**
     * @brief Find the first actual selected row, ignoring hidden gaps in its interval.
     * @param model Current projection.
     * @return First selected index or no value.
     */
    [[nodiscard]] std::optional<std::uint32_t> First(const TreeModel& model) const noexcept;

    /**
     * @brief Enumerate enabled, visible selected indices without allocating a copy.
     * @param model Current projection.
     * @param visit Callback returning false to stop.
     */
    void Visit(const TreeModel& model, const std::function<bool(std::uint32_t)>& visit) const;

private:

    /**
     * @brief Ordered, nonoverlapping preorder spans with exclusive ends.
     */
    Intervals ranges_;

    /**
     * @brief Actual interactive rows covered by ranges, excluding hidden and disabled rows.
     */
    std::size_t count_ = 0;
};

}

#endif
