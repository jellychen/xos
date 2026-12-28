/**
 * @file camera.h
 * @brief One completed orbit, pan, wheel burst or view command.
 */

#ifndef APP_SR3D_HISTORICAL_ITEMS_CAMERA_H
#define APP_SR3D_HISTORICAL_ITEMS_CAMERA_H

#include "app/sr3d/event/camera.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Retain both camera poses without storing intermediate frames.
 */
struct CameraItem {
    OrbitPose before_;
    OrbitPose after_;
};

/**
 * @brief Commit a pending wheel burst or orbit before a different edit.
 */
struct FinishNavigation {};

/**
 * @brief Apply an existing camera pose without recording another edit.
 */
struct RestoreCamera {
    OrbitPose pose_;
};

}

#endif
