/**
 * @file project-camera.h
 * @brief Carry the document lens and projection independently of live navigation gestures.
 */

#ifndef APP_SR3D_MODEL_PROJECT_CAMERA_H
#define APP_SR3D_MODEL_PROJECT_CAMERA_H

#include "camera-lens.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Store the perspective parameters even while the active camera is orthographic.
 */
struct ProjectCamera {
    /**
     * @brief Last accepted physical lens and the projection active at save time.
     */
    CameraLens lens_;
    bool       perspective_ = true;

    /**
     * @brief Compare persisted camera settings when recording edits and choosing a file version.
     * @param other Camera to compare.
     * @return True when both documents have the same lens and projection.
     */
    bool operator==(const ProjectCamera& other) const = default;
};

}

#endif
