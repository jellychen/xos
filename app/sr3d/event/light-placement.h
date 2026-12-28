/**
 * @file light-placement.h
 * @brief Commit one direct manipulation after the dashboard releases pointer capture.
 */
#ifndef APP_SR3D_EVENT_LIGHT_PLACEMENT_H
#define APP_SR3D_EVENT_LIGHT_PLACEMENT_H

#include "app/sr3d/model/lamp.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief The controller rejects stale releases using the index and initial lamp snapshot.
 */
struct LightPlacement {
    /**
     * @brief Selected document row and its values before and after a completed gesture.
     */
    int  index_;
    Lamp before_;
    Lamp after_;
};

/** @brief Synchronous Escape query for the current viewport gesture only. */
struct CancelLightGesture {
    bool& handled_;
};
}
#endif
