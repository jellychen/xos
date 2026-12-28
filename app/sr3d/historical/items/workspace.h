/**
 * @file workspace.h
 * @brief Reversible workspace preferences independent of geometry and camera updates.
 */
#ifndef APP_SR3D_HISTORICAL_ITEMS_WORKSPACE_H
#define APP_SR3D_HISTORICAL_ITEMS_WORKSPACE_H

#include <string>

#include "restore-pane.h"

#include "language.h"

namespace XOS::Sr3d::Detail {

/** @brief One completed inspector drag, reset or keyboard adjustment. */
struct PaneItem {
    float    before_;
    float    after_;
    PaneAxis axis_ = PaneAxis::SIDEBAR_WIDTH;
};

}
#endif
