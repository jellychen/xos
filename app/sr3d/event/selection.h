/**
 * @file selection.h
 * @brief Transfer one completed hit test to the owning document.
 */

#ifndef APP_SR3D_EVENT_SELECTION_H
#define APP_SR3D_EVENT_SELECTION_H

#include <vector>

namespace XOS::Sr3d::Detail {

/**
 * @brief One atomic canvas selection. No scene handles cross the event bus.
 */
struct ObjectSelection {
    /**
     * @brief Distinct document indices. Both a blank click and an empty box yield no hits.
     */
    std::vector<int> hits_;
    /**
     * @brief Toggle only the hit elements when Shift was held on press.
     */
    bool toggle_{};

    /**
     * @brief Share the same miss behavior for clicks and rectangles.
     * @param selected Whether any objects are currently selected.
     * @return True if the operation may change the current selection.
     */
    [[nodiscard]] bool ShouldPublish(bool selected) const noexcept {
        return !hits_.empty() || (selected && !toggle_);
    }
};

}

#endif
