/**
 * @file tree-selection.cc
 * @brief Implements compressed tree selection and stable-ID remapping.
 */

#include "tree-selection.h"

#include "tree-model.h"

#include <algorithm>
#include <iterator>
#include <utility>
#include <vector>

namespace XOS::UI::Detail {

/**
 * @brief Store an entire contiguous selection while the model counts interactive rows.
 * @param model Current projection.
 * @param first Inclusive preorder position.
 * @param end Exclusive preorder position.
 * @return True when the logical selection changed.
 */
bool TreeSelection::SetRange(const TreeModel& model, std::uint32_t first, std::uint32_t end) {
    const auto count =
        first < end ? model.CountEnabledBefore(end) - model.CountEnabledBefore(first) : 0;
    if ((count == 0 && count_ == 0) ||
        (ranges_.size() == 1 && count == count_ && ranges_.begin()->first == first &&
         ranges_.begin()->second == end)) {
        return false;
    }
    std::map<std::uint32_t, std::uint32_t> next;
    if (count != 0) {
        next.emplace(first, end);
    }
    ranges_.swap(next);
    count_ = count;
    return true;
}

/**
 * @brief Compress sorted interactive nodes into adjacent preorder spans.
 * @param points Sorted, unique row positions.
 * @return True when the stored spans changed.
 */
bool TreeSelection::SetPoints(std::span<const std::uint32_t> points) {
    std::map<std::uint32_t, std::uint32_t> next;
    for (std::size_t i = 0; i < points.size();) {
        const auto first = points[i];
        auto       end   = first + 1;
        while (++i < points.size() && points[i] == end) {
            ++end;
        }
        next.emplace_hint(next.end(), first, end);
    }
    return SetIntervals(std::move(next), points.size());
}

/**
 * @brief Half-open preorder spans. Count excludes disabled and collapsed members.
 * @param next Replacement state.
 * @param count Number of entries in the range.
 * @return True if the change to intervals was accepted.
 */
bool TreeSelection::SetIntervals(Intervals next, std::size_t count) {
    if (count_ == count && ranges_ == next) {
        return false;
    }
    ranges_.swap(next);
    count_ = count;
    return true;
}

/**
 * @brief Toggle one selected position and merge adjacent spans.
 * @param model Current projection.
 * @param index Enabled visible position.
 */
void TreeSelection::Toggle(const TreeModel& model, std::uint32_t index) {
    if (Remove(model, index, index + 1)) {
        return;
    }
    auto next  = ranges_.lower_bound(index);
    auto first = index;
    auto end   = index + 1;
    if (next != ranges_.begin()) {
        const auto previous = std::prev(next);
        if (previous->second == index) {
            first = previous->first;
            ranges_.erase(previous);
        }
    }
    if (next != ranges_.end() && next->first == end) {
        end  = next->second;
        next = ranges_.erase(next);
    }
    ranges_.emplace_hint(next, first, end);
    ++count_;
}

/**
 * @brief Subtract an interval without enumerating the selected descendants it contains.
 * @param model Projection before changing visibility or enabled state.
 * @param first Inclusive boundary.
 * @param end Exclusive boundary.
 * @return True when any actual selection was removed.
 */
bool TreeSelection::Remove(const TreeModel& model, std::uint32_t first, std::uint32_t end) {
    if (first >= end || ranges_.empty()) {
        return false;
    }
    auto it = ranges_.upper_bound(first);
    if (it != ranges_.begin() && std::prev(it)->second > first) {
        --it;
    }
    std::size_t removed = 0;
    while (it != ranges_.end() && it->first < end) {
        const auto begin = it->first;
        const auto limit = it->second;
        removed += model.CountEnabledBefore(std::min(end, limit)) -
                   model.CountEnabledBefore(std::max(first, begin));
        if (begin < first) {
            it->second = first;
            ++it;
        } else {
            it = ranges_.erase(it);
        }
        if (limit > end) {
            ranges_.emplace_hint(it, end, limit);
            break;
        }
    }
    count_ -= removed;
    if (count_ == 0) {
        ranges_.clear();
    }
    return removed != 0;
}

/**
 * @brief Rebuild membership from stable IDs, using a linear scan for dense selections.
 * @param previous Old model.
 * @param next Replacement model.
 */
void TreeSelection::Remap(const TreeModel& previous, const TreeModel& next) {
    if (count_ == 0) {
        return;
    }
    constexpr std::size_t kDenseThreshold = 256;
    if (count_ > kDenseThreshold && count_ > next.Size() / 64) {
        std::vector<std::uint8_t> selected(next.Size());
        Visit(previous, [&](std::uint32_t old) {
            const auto index = next.Find(previous.Get(old).id_);
            if (index != TreeModel::no_node_) {
                selected[index] = 1;
            }
            return true;
        });
        std::map<std::uint32_t, std::uint32_t> ranges;
        std::optional<std::uint32_t>           first;
        std::uint32_t                          end   = 0;
        std::size_t                            count = 0;
        const auto                             flush = [&] {
            if (first) {
                ranges.emplace_hint(ranges.end(), *first, end);
                first.reset();
            }
        };

        /*
         * Only enabled, visible rows can break a selection interval. A collapsed branch
         * or disabled rows between consecutive selected rows take no extra interval storage.
         */
        for (std::uint32_t index = 0; index < next.Size(); index = next.NextVisible(index)) {
            if (!next.Get(index).enabled_) {
                continue;
            }
            if (selected[index]) {
                if (!first) {
                    first = index;
                }
                end = index + 1;
                ++count;
            } else {
                flush();
            }
        }
        flush();
        ranges_.swap(ranges);
        count_ = count;
        return;
    }

    std::vector<std::uint32_t> points;
    points.reserve(std::min(count_, next.Size()));
    Visit(previous, [&](std::uint32_t old) {
        const auto index = next.Find(previous.Get(old).id_);
        if (index != TreeModel::no_node_ && next.Rank(index, true)) {
            points.push_back(index);
        }
        return true;
    });
    std::ranges::sort(points);
    static_cast<void>(SetPoints(points));
}

/**
 * @brief Read the count maintained by selection edits.
 * @return Actual selected rows.
 */
std::size_t TreeSelection::Count() const noexcept {
    return count_;
}

/**
 * @brief Find the nearest containing interval.
 * @param index Known interactive preorder position.
 * @return True when selected.
 */
bool TreeSelection::Contains(std::uint32_t index) const noexcept {
    const auto it = ranges_.upper_bound(index);
    return it != ranges_.begin() && std::prev(it)->second > index;
}

/**
 * @brief Resolve the first selected row without walking a hidden prefix.
 * @param model Current projection.
 * @return First selected row or no value.
 */
std::optional<std::uint32_t> TreeSelection::First(const TreeModel& model) const noexcept {
    if (count_ == 0) {
        return std::nullopt;
    }
    for (const auto& [first, end] : ranges_) {
        const auto rank = model.CountEnabledBefore(first);
        if (rank < model.CountEnabledBefore(end)) {
            return model.Select(rank, true);
        }
    }
    return std::nullopt;
}

/**
 * @brief Enumerate spans using direct traversal for dense ranges and rank lookup for sparse ones.
 * @param model Current projection.
 * @param visit Callback returning false to stop.
 */
void TreeSelection::Visit(const TreeModel& model, const std::function<bool(std::uint32_t)>& visit)
    const {
    for (const auto& [first, end] : ranges_) {
        auto       rank      = model.CountEnabledBefore(first);
        const auto finalRank = model.CountEnabledBefore(end);
        const auto count     = finalRank - rank;
        if (count == 0) {
            continue;
        }
        if (end - first <= count * 8) {
            for (auto index = model.Select(rank, true); index < end;
                 index      = model.NextVisible(index)) {
                if (model.Get(index).enabled_ && !visit(index)) {
                    return;
                }
            }
        } else {
            for (; rank < finalRank; ++rank) {
                if (!visit(model.Select(rank, true))) {
                    return;
                }
            }
        }
    }
}

}
