/**
 * @file row-run.h
 * @brief Map a consecutive run of ascending or descending row identities to logical offsets.
 */

#ifndef XOS_UI_VIEW_MODEL_ROW_RUN_H
#define XOS_UI_VIEW_MODEL_ROW_RUN_H

#include "selection-model.h"
#include <algorithm>

namespace XOS::UI::Detail {

/**
 * @brief Map a consecutive run of ascending or descending row identities to logical offsets.
 */
struct RowRun {
    /**
     * @brief Display position of the first identity in the run.
     */
    std::size_t offset_;

    /**
     * @brief Row identity at the start of the run.
     */
    RowId first_;

    /**
     * @brief Row identity at the end of the run.
     */
    RowId last_;

    /**
     * @brief Compare the stored values for equality.
     * @return True when both values compare equal.
     */
    bool operator==(const RowRun&) const noexcept = default;

    /**
     * @brief Read the smaller endpoint of the row identity run.
     * @return Smaller of the endpoint identities.
     */
    RowId Low() const noexcept {
        return std::min(first_, last_);
    }

    /**
     * @brief Read the larger endpoint of the row identity run.
     * @return Larger of the endpoint identities.
     */
    RowId High() const noexcept {
        return std::max(first_, last_);
    }

    /**
     * @brief Compute the boundary of the current row run.
     * @return End boundary of the row run.
     */
    std::size_t End() const noexcept {
        return offset_ + (High() - Low()) + 1;
    }

    /**
     * @brief Resolve the row identity at the requested offset.
     * @param index Zero-based position in the collection.
     * @return Row identity at the requested position.
     */
    RowId At(std::size_t index) const noexcept {
        const auto delta = index - offset_;
        return first_ <= last_ ? first_ + delta : first_ - delta;
    }
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_VIEW_MODEL_ROW_RUN_H
