/**
 * @file list-row-heights.cc
 * @brief Implements cumulative geometry for a variable-height virtual list.
 */

#include "list-row-heights.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <utility>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Read the size of the cumulative block ending at a Fenwick index.
 * @param index One-based index.
 * @return Number of rows represented by that index.
 */
std::size_t BlockSize(std::size_t index) noexcept {
    return index & (std::size_t{0} - index);
}

}

/**
 * @brief Store the upper bound used to validate all indexed heights.
 * @param maximumHeight Maximum supported row height in logical pixels.
 */
ListRowHeights::ListRowHeights(float maximumHeight) noexcept : maximum_height_(maximumHeight) {
}

/**
 * @brief Validate an indexed row height.
 * @param height Proposed logical height.
 * @return True when finite and within the configured bounds.
 */
bool ListRowHeights::IsHeightValid(float height) const noexcept {
    return height >= 1 && height <= maximum_height_ && std::isfinite(height);
}

/**
 * @brief Build the partial extents from a validated set of heights.
 * @param heights Proposed heights in source order.
 * @return True when the input was valid and installed.
 */
bool ListRowHeights::Assign(std::span<const float> heights) {
    std::vector<double> sums(heights.size() + 1);
    double              extent = 0;
    for (std::size_t index = 1; index < sums.size(); ++index) {
        const auto height = heights[index - 1];
        if (!IsHeightValid(height)) {
            return false;
        }
        extent += height;
        sums[index] += height;
        const auto parent = index + BlockSize(index);
        if (parent < sums.size()) {
            sums[parent] += sums[index];
        }
    }
    heights_.assign(heights.begin(), heights.end());
    sums_   = std::move(sums);
    extent_ = extent;
    measured_counts_.clear();
    measured_ = 0;
    estimate_ = 0;
    first_ = retired_measured_ = 0;
    retired_extent_ = origin_ = 0;
    return true;
}

/**
 * @brief Install an index with every height estimated until measured.
 * @param count Number of logical rows.
 * @param estimate Initial logical height for each unmeasured row.
 * @return True when the estimated model is installed.
 */
bool ListRowHeights::AssignEstimated(std::size_t count, float estimate) {
    if (!IsHeightValid(estimate)) {
        return false;
    }
    std::vector<float>       heights(count);
    std::vector<double>      sums(count + 1);
    std::vector<std::size_t> measuredCounts(count + 1);
    heights_         = std::move(heights);
    sums_            = std::move(sums);
    measured_counts_ = std::move(measuredCounts);
    extent_          = 0;
    measured_        = 0;
    estimate_        = estimate;
    first_ = retired_measured_ = 0;
    retired_extent_ = origin_ = 0;
    return true;
}

/**
 * @brief Refine the common height estimate without updating individual unknown rows.
 */
void ListRowHeights::UpdateEstimate() noexcept {
    if (IsEstimated() && measured_ != retired_measured_) {
        estimate_ = (extent_ - retired_extent_) / (measured_ - retired_measured_);
        if (first_ != 0) {
            origin_ = GetIndexedTop(first_);
        }
    }
}

/**
 * @brief Check whether any unresolved rows use an estimate.
 * @return True when this is a measured-height model.
 */
bool ListRowHeights::IsEstimated() const noexcept {
    return estimate_ > 0;
}

/**
 * @brief Append a height and add its partial extent to the index.
 * @param height New logical height.
 * @return True when the height was accepted.
 */
bool ListRowHeights::Append(float height) {
    return Append(std::span(&height, 1));
}

/**
 * @brief Validate the entire known suffix before extending its storage.
 * @param heights Logical row heights in source order.
 * @return True when the batch was appended to an installed index.
 */
bool ListRowHeights::Append(std::span<const float> heights) {
    if (IsEmpty() ||
        !std::ranges::all_of(heights, [this](float height) { return IsHeightValid(height); })) {
        return false;
    }
    return IsEstimated() ? AppendRows<true>(heights.size(), heights)
                         : AppendRows<false>(heights.size(), heights);
}

/**
 * @brief Add rows with unknown heights to the estimated suffix.
 * @param count Number of unmeasured rows.
 * @return True when the estimated index was extended.
 */
bool ListRowHeights::AppendEstimated(std::size_t count) {
    return IsEstimated() && AppendRows<true>(count, {});
}

/**
 * @brief Extend storage and build new Fenwick blocks without scanning existing rows.
 * @tparam Estimated True when measured counts are indexed with heights.
 * @param count Number of new entries.
 * @param heights Known heights in order, or empty for unknown entries.
 * @return True when the extended storage is representable.
 */
template <bool Estimated>
bool ListRowHeights::AppendRows(std::size_t count, std::span<const float> heights) {
    const auto oldSize = heights_.size();
    if (count > sums_.max_size() - sums_.size()) {
        return false;
    }
    if (count == 0) {
        return true;
    }
    const auto size = oldSize + count;
    try {
        heights_.resize(size);
        sums_.resize(size + 1);
        if constexpr (Estimated) {
            measured_counts_.resize(size + 1);
        }
    } catch (...) {
        heights_.resize(oldSize);
        sums_.resize(oldSize + 1);
        if constexpr (Estimated) {
            measured_counts_.resize(oldSize + 1);
        }
        throw;
    }

    constexpr auto kLevels = std::numeric_limits<std::size_t>::digits;

    /*
     * Only blocks whose bits are set in the previous prefix can be read by a carry.
     */
    std::array<double, kLevels>                      pending;
    std::array<std::size_t, Estimated ? kLevels : 0> pendingMeasured;
    for (auto index = oldSize; index != 0; index -= BlockSize(index)) {
        const auto level = std::countr_zero(index);
        pending[level]   = sums_[index];
        if constexpr (Estimated) {
            pendingMeasured[level] = measured_counts_[index];
        }
    }
    const bool known = !heights.empty();
    for (auto index = oldSize + 1; index <= size; ++index) {
        const auto height   = known ? heights[index - oldSize - 1] : 0.f;
        heights_[index - 1] = height;
        extent_ += height;
        auto       sum      = static_cast<double>(height);
        auto       measured = static_cast<std::size_t>(known);
        const auto level    = std::countr_zero(index);

        /*
         * The lower set bits of the previous prefix merge into the block ending here.
         */
        for (int lower = 0; lower < level; ++lower) {
            sum += pending[lower];
            if constexpr (Estimated) {
                measured += pendingMeasured[lower];
            }
        }
        sums_[index] = pending[level] = sum;
        if constexpr (Estimated) {
            measured_counts_[index] = pendingMeasured[level] = measured;
        }
    }
    if constexpr (Estimated) {
        measured_ += known ? count : 0;
    }
    return true;
}

/**
 * @brief Exclude the old prefix without visiting retired rows individually.
 * @param count Number of active rows removed from the logical start.
 */
void ListRowHeights::DropPrefix(std::size_t count) noexcept {
    if (count == 0) {
        return;
    }
    first_ += count;
    if (first_ >= (heights_.size() - first_) / 2) {
        Compact();
        return;
    }
    retired_extent_   = 0;
    retired_measured_ = 0;
    for (auto index = first_; index != 0; index -= BlockSize(index)) {
        retired_extent_ += sums_[index];
        if (IsEstimated()) {
            retired_measured_ += measured_counts_[index];
        }
    }
    origin_ = GetIndexedTop(first_);
}

/**
 * @brief Rebase the storage in place to keep the retired prefix below the retained size.
 */
void ListRowHeights::Compact() noexcept {
    const auto count     = heights_.size() - first_;
    const bool estimated = IsEstimated();
    std::move(heights_.begin() + first_, heights_.end(), heights_.begin());
    heights_.resize(count);
    sums_.resize(count + 1);
    std::ranges::fill(sums_, 0);
    if (estimated) {
        measured_counts_.resize(count + 1);
        std::ranges::fill(measured_counts_, 0);
    }
    extent_   = 0;
    measured_ = 0;
    for (std::size_t index = 1; index <= count; ++index) {
        const auto height = heights_[index - 1];
        const auto parent = index + BlockSize(index);
        extent_ += height;
        sums_[index] += height;
        if (estimated) {
            measured_ += height > 0;
            measured_counts_[index] += height > 0;
        }
        if (parent <= count) {
            sums_[parent] += sums_[index];
            if (estimated) {
                measured_counts_[parent] += measured_counts_[index];
            }
        }
    }
    first_ = retired_measured_ = 0;
    retired_extent_ = origin_ = 0;
}

/**
 * @brief Validate all heights before publishing changes to their partial extents.
 * @param first Index of the first replacement.
 * @param heights Logical heights in source order.
 * @return Number of changed rows, or no value when the range is invalid.
 */
std::optional<std::size_t> ListRowHeights::SetRange(
    std::size_t            first,
    std::span<const float> heights) noexcept {
    const auto count = heights_.size() - first_;
    if (first > count || heights.size() > count - first ||
        !std::ranges::all_of(heights, [this](float height) { return IsHeightValid(height); })) {
        return std::nullopt;
    }
    if (heights.empty()) {
        return 0;
    }
    return IsEstimated() ? UpdateRange<true>(first_ + first, heights)
                         : UpdateRange<false>(first_ + first, heights);
}

/**
 * @brief Accumulate each affected Fenwick block once for the batch.
 * @tparam Estimated Whether to track previously unknown heights.
 * @param first Index of the first replacement.
 * @param heights Nonempty span of validated heights.
 * @return Number of rows that acquired a different known height.
 */
template <bool Estimated>
std::size_t ListRowHeights::UpdateRange(
    std::size_t            first,
    std::span<const float> heights) noexcept {
    /*
     * Point edits visit a single ancestor path without preparing a batch.
     */
    if (heights.size() == 1) {
        const auto height = heights.front();
        const auto old    = std::exchange(heights_[first], height);
        const auto delta  = static_cast<double>(height) - old;
        if (delta == 0) {
            return 0;
        }
        extent_ += delta;
        if constexpr (Estimated) {
            measured_ += old == 0;
        }
        for (auto index = first + 1; index < sums_.size(); index += BlockSize(index)) {
            sums_[index] += delta;
            if constexpr (Estimated) {
                measured_counts_[index] += old == 0;
            }
        }
        return 1;
    }

    /*
     * Keep the changes for the disjoint blocks covering the prefix processed so far.
     * Crossing a block boundary merges its smaller blocks once, like a binary carry.
     */
    constexpr auto              kLevels = std::numeric_limits<std::size_t>::digits;
    std::array<double, kLevels> pending{};
    std::array<std::size_t, Estimated ? kLevels : 0> pendingMeasured{};
    const auto                                       last          = first + heights.size();
    std::size_t                                      changed       = 0;
    std::size_t                                      totalMeasured = 0;
    double                                           extentDelta   = 0;
    for (auto index = first + 1; index <= last; ++index) {
        const auto height   = heights[index - first - 1];
        const auto old      = std::exchange(heights_[index - 1], height);
        auto       delta    = static_cast<double>(height) - old;
        auto       measured = std::size_t(old == 0);
        changed += delta != 0;
        extentDelta += delta;
        if constexpr (Estimated) {
            totalMeasured += measured;
        }
        const auto level = std::countr_zero(index);
        for (int lower = 0; lower < level; ++lower) {
            delta += std::exchange(pending[lower], 0.0);
            if constexpr (Estimated) {
                measured += std::exchange(pendingMeasured[lower], 0);
            }
        }
        pending[level] = delta;
        sums_[index] += delta;
        if constexpr (Estimated) {
            pendingMeasured[level] = measured;
            measured_counts_[index] += measured;
        }
    }
    if (changed == 0) {
        return 0;
    }

    /*
     * Any touched block ending after the batch contains its last row. Walk that
     * ancestor path once and expand the accumulated change as the blocks grow.
     */
    int         covered      = 0;
    double      tail         = 0;
    std::size_t tailMeasured = 0;
    for (auto index = last + BlockSize(last); index < sums_.size(); index += BlockSize(index)) {
        const auto level = std::countr_zero(index);
        for (; covered < level; ++covered) {
            tail += pending[covered];
            if constexpr (Estimated) {
                tailMeasured += pendingMeasured[covered];
            }
        }
        sums_[index] += tail;
        if constexpr (Estimated) {
            measured_counts_[index] += tailMeasured;
        }
    }
    extent_ += extentDelta;
    if constexpr (Estimated) {
        measured_ += totalMeasured;
    }
    return changed;
}

/**
 * @brief Check whether individual heights have been installed.
 * @return True when no index has been installed, including an unconfigured uniform list.
 */
bool ListRowHeights::IsEmpty() const noexcept {
    return sums_.empty();
}

/**
 * @brief Read an existing height directly.
 * @param index Row index.
 * @return Logical row height.
 */
float ListRowHeights::GetHeight(std::size_t index) const noexcept {
    const auto known = GetKnownHeight(index);
    return known > 0 ? known : static_cast<float>(estimate_);
}

/**
 * @brief Read the known and estimated portions of a Fenwick block.
 * @param index One-based index of the block.
 * @return Logical height of all rows in the block.
 */
double ListRowHeights::GetBlock(std::size_t index) const noexcept {
    if (!IsEstimated()) {
        return sums_[index];
    }

    /*
     * Round each estimated block once before adding it to the prefix. Both callers
     * need the same rounding even when the compiler inlines and contracts their arithmetic.
     */
    const auto unknown = static_cast<double>(BlockSize(index) - measured_counts_[index]);
    return std::fma(unknown, estimate_, sums_[index]);
}

/**
 * @brief Sum partial extents up to a row boundary.
 * @param index Boundary index from zero through the row count.
 * @return Logical coordinate of that boundary.
 */
double ListRowHeights::GetTop(std::size_t index) const noexcept {
    if (index == 0) {
        return 0;
    }
    const auto count = heights_.size() - first_;
    if (index == count) {
        return extent_ - retired_extent_ + (count - (measured_ - retired_measured_)) * estimate_;
    }
    return GetIndexedTop(first_ + index) - origin_;
}

/**
 * @brief Sum physical prefixes in the same order used by Find.
 * @param index Boundary that includes any retired prefix.
 * @return Cumulative coordinate in storage order.
 */
double ListRowHeights::GetIndexedTop(std::size_t index) const noexcept {
    /*
     * Sum the same prefixes as Find. Reversing their order can round an
     * estimated row boundary to the opposite side of an exact scroll target.
     */
    double      offset = 0;
    std::size_t prefix = 0;
    while (index != 0) {
        const auto step = std::bit_floor(index);
        prefix += step;
        offset += GetBlock(prefix);
        index -= step;
    }
    return offset;
}

/**
 * @brief Search cumulative extents by descending the Fenwick tree.
 * @param offset Logical viewport boundary.
 * @param end True for the exclusive viewport end.
 * @return Row at the start or exclusive row at the end.
 */
std::size_t ListRowHeights::Find(double offset, bool end) const noexcept {
    if (!(offset > 0)) {
        return 0;
    }
    const auto count = heights_.size() - first_;
    if (offset >= GetTop(count)) {
        return count;
    }
    std::size_t index = 0;
    double      top   = 0;
    for (auto step = std::bit_floor(heights_.size()); step != 0; step >>= 1) {
        const auto next = index + step;
        if (next >= heights_.size()) {
            continue;
        }
        const auto boundary = top + GetBlock(next);
        const auto relative = boundary - origin_;
        if (relative < offset || (!end && relative == offset)) {
            index = next;
            top   = boundary;
        }
    }
    return index - first_ + (end && index < heights_.size());
}

}
