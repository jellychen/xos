/**
 * @file selection-marks.h
 * @brief Tracks only selected slots, independent of the size of the unedited surface.
 */

#ifndef TS_SURFACE_OPERATOR_SELECTION_MARKS_H
#define TS_SURFACE_OPERATOR_SELECTION_MARKS_H

#include "surface/types.h"

#include <algorithm>
#include <array>
#include <unordered_set>

namespace XOS::TS::Surface::Detail {

/**
 * @brief Marks unique handles in encounter order without a whole-mesh bitmap.
 * @details Small point, edge and polygon edits stay on the stack.
 */
class SelectionMarks final {
public:

    /**
     * @brief Records a vertex, edge or face slot.
     * @param index Live slot in the caller's element domain.
     * @return True on the first occurrence only.
     */
    [[nodiscard]] bool Insert(IndexType index) {
        if (!large_.empty()) {
            return large_.insert(index).second;
        }
        if (Contains(index)) {
            return false;
        }
        if (count_ < local_.size()) {
            local_[count_++] = index;
        } else {
            large_.reserve(2 * local_.size());
            large_.insert(local_.begin(), local_.end());
            large_.insert(index);
        }
        return true;
    }

    /**
     * @brief Tests whether a slot is part of the selection.
     * @param index Slot in the same element domain.
     * @return True for a previously recorded slot.
     */
    [[nodiscard]] bool Contains(IndexType index) const {
        if (!large_.empty()) {
            return large_.contains(index);
        }
        const auto end = local_.begin() + count_;
        return std::find(local_.begin(), end, index) != end;
    }

private:

    /**
     * @brief Inline slots and the number initialized before the first spill.
     */
    std::array<IndexType, 16> local_;
    size_t                    count_ = 0;

    /**
     * @brief Active set once the selection grows beyond the inline capacity.
     */
    std::unordered_set<IndexType> large_;
};

}

#endif
