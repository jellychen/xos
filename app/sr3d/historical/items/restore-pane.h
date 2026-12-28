/**
 * @file restore-pane.h
 * @brief Request the preferred panel extent in logical points.
 */
#ifndef APP_SR3D_HISTORICAL_ITEMS_RESTORE_PANE_H
#define APP_SR3D_HISTORICAL_ITEMS_RESTORE_PANE_H

namespace XOS::Sr3d::Detail {

/** @brief Request the axis of the affected divider. */
enum class PaneAxis {
    SIDEBAR_WIDTH,
    SCENE_HEIGHT
};

/** @brief Restore one pane without disturbing its perpendicular divider. */
struct RestorePane {
    float    extent_;
    PaneAxis axis_ = PaneAxis::SIDEBAR_WIDTH;
};

}
#endif
