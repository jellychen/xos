/**
 * @file cut-preview.h
 * @brief Keep the temporary loop-cut preview synchronized across input devices.
 */

#ifndef APP_SR3D_EVENT_CUT_PREVIEW_H
#define APP_SR3D_EVENT_CUT_PREVIEW_H

#include <optional>

namespace XOS::Sr3d::Detail {

/**
 * @brief Update the captured loop without changing the source topology or tool.
 */
struct CutPreview {
    /**
     * @brief Number of equally spaced cuts, from one through sixteen.
     */
    int count_;
    /**
     * @brief Physical Shift state, absent for a wheel or inspector step.
     */
    std::optional<bool> centered_;
};

}

#endif
