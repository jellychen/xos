/**
 * @file list-row-heights.h
 * @brief Indexes mutable geometry for a variable-height virtual list.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_CONTAINER_LIST_ROW_HEIGHTS_H
#define NXR_UI_VIEW_CONTROLLER_CONTAINER_LIST_ROW_HEIGHTS_H

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace XOS::UI::Detail {

/**
 * @brief Stores heights and a Fenwick tree of cumulative extents in logical pixels.
 */
class ListRowHeights final {
public:

    /**
     * @brief Create an index with the standard list row height limit.
     */
    ListRowHeights() = default;

    /**
     * @brief Configure an index for a different range of layout extents.
     * @param maximumHeight Maximum accepted finite height in logical pixels.
     */
    explicit ListRowHeights(float maximumHeight) noexcept;

    /**
     * @brief Install heights and build the cumulative index in linear time.
     * @param heights Logical heights from one pixel to the configured limit.
     * @return True after successful installation.
     */
    [[nodiscard]] bool Assign(std::span<const float> heights);

    /**
     * @brief Initialize a model whose heights will be measured as rows are realized.
     * @param count Logical number of rows.
     * @param estimate Initial height used for unmeasured rows.
     * @return True when the estimate is valid and the index is installed.
     */
    [[nodiscard]] bool AssignEstimated(std::size_t count, float estimate);

    /**
     * @brief Use the mean of the measured rows when estimating still-unknown heights.
     */
    void UpdateEstimate() noexcept;

    /**
     * @brief Check whether this index starts with estimated row heights.
     * @return True when row measurement can refine cumulative geometry.
     */
    [[nodiscard]] bool IsEstimated() const noexcept;

    /**
     * @brief Append a height and extend the cumulative index.
     * @param height Logical height from one pixel to the configured limit.
     * @return True when the new height is valid.
     */
    [[nodiscard]] bool Append(float height);

    /**
     * @brief Validate a batch and extend the known or estimated index in amortized O(k + log n).
     * @param heights New known logical heights in source order.
     * @return True when the entire batch was accepted.
     */
    [[nodiscard]] bool Append(std::span<const float> heights);

    /**
     * @brief Extend an estimated index with unmeasured rows.
     * @param count Number of new logical rows at the tail.
     * @return True when the index uses estimates and the entire extent was accepted.
     */
    [[nodiscard]] bool AppendEstimated(std::size_t count);

    /**
     * @brief Retire the oldest indexed rows and periodically compact the retained storage.
     * @param count Number of active rows to retire, no greater than the active row count.
     */
    void DropPrefix(std::size_t count) noexcept;

    /**
     * @brief Validate and update a contiguous range of indexed heights.
     * @details Combines shared Fenwick blocks in O(heights.size() + log n) time.
     * @param first Index of the first replacement, or the row count for an empty range.
     * @param heights Logical heights between 1 and 32767 inclusive.
     * @return Number of modified rows, or no value when the range or a height is invalid.
     */
    [[nodiscard]] std::optional<std::size_t> SetRange(
        std::size_t            first,
        std::span<const float> heights) noexcept;

    /**
     * @brief Check whether the list uses indexed heights.
     * @return True when no index has been configured. An indexed model can contain zero rows.
     */
    [[nodiscard]] bool IsEmpty() const noexcept;

    /**
     * @brief Read the height of an existing row.
     * @param index Existing row index.
     * @return Height in logical pixels.
     */
    [[nodiscard]] float GetHeight(std::size_t index) const noexcept;

    /**
     * @brief Read only an explicitly known height.
     * @param index Existing row index.
     * @return Logical height in pixels, or zero until the row has been measured.
     */
    [[nodiscard]] float GetKnownHeight(std::size_t index) const noexcept {
        return heights_[first_ + index];
    }

    /**
     * @brief Calculate the boundary before an existing row or the end of the list.
     * @param index Boundary index.
     * @return Cumulative position in logical pixels.
     */
    [[nodiscard]] double GetTop(std::size_t index) const noexcept;

    /**
     * @brief Locate the start or exclusive end of a viewport in the cumulative index.
     * @param offset Logical distance from the start of the list.
     * @param end True to return the first boundary at or after the offset.
     * @return The containing row or exclusive boundary, clamped to the row count.
     */
    [[nodiscard]] std::size_t Find(double offset, bool end) const noexcept;

private:

    /**
     * @brief Extend the Fenwick tree, accumulating the old prefix once before the new rows.
     * @tparam Estimated True when the model also indexes measured row counts.
     * @param count Number of new tail entries.
     * @param heights Known values in source order, or empty for an estimated suffix.
     * @return True when the resulting storage sizes are representable.
     */
    template <bool Estimated>
    bool AppendRows(std::size_t count, std::span<const float> heights);

    /**
     * @brief Rebuild the cumulative index in place after enough of its prefix has expired.
     */
    void Compact() noexcept;

    /**
     * @brief Read a boundary in storage coordinates using the same block order as lookup.
     * @param index Physical boundary index from the beginning of the storage.
     * @return Cumulative coordinate including the unused prefix.
     */
    [[nodiscard]] double GetIndexedTop(std::size_t index) const noexcept;

    /**
     * @brief Validate a proposed row height against the current limit.
     * @param height Candidate in logical pixels.
     * @return True for an accepted finite height.
     */
    [[nodiscard]] bool IsHeightValid(float height) const noexcept;

    /**
     * @brief Apply a validated batch to the known sums and, for estimated lists, measured counts.
     * @tparam Estimated True when unknown rows use a shared estimate.
     * @param first Index of the first replacement.
     * @param heights Valid logical heights in model order.
     * @return Number of rows that acquired a different known height.
     */
    template <bool Estimated>
    std::size_t UpdateRange(std::size_t first, std::span<const float> heights) noexcept;

    /**
     * @brief Read one indexed cumulative block, including estimates for unknown rows.
     * @param index One-based ending index of the block.
     * @return Logical height of the whole block.
     */
    [[nodiscard]] double GetBlock(std::size_t index) const noexcept;

    /**
     * @brief Known logical heights in source order, with zero for unmeasured rows.
     */
    std::vector<float> heights_;

    /**
     * @brief One-based partial extents of known heights.
     */
    std::vector<double> sums_;

    /**
     * @brief Known logical extent for constant-time viewport clamping.
     */
    double extent_ = 0;

    /**
     * @brief Physical index of the oldest active row.
     */
    std::size_t first_ = 0;

    /**
     * @brief Known height of the retired prefix until it is compacted away.
     */
    double retired_extent_ = 0;

    /**
     * @brief Current cumulative height of the retired prefix, including estimated rows.
     */
    double origin_ = 0;

    /**
     * @brief Fenwick block counts of measured rows, allocated only for estimated models.
     */
    std::vector<std::size_t> measured_counts_;

    /**
     * @brief Total number of rows whose heights have been measured.
     */
    std::size_t measured_ = 0;

    /**
     * @brief Measured rows in the retired prefix until compaction.
     */
    std::size_t retired_measured_ = 0;

    /**
     * @brief Current height used for unknown rows, or zero for an explicitly sized model.
     */
    double estimate_ = 0;

    /**
     * @brief Maximum supported height for one indexed row.
     */
    float maximum_height_ = 32767.f;
};

}

#endif
