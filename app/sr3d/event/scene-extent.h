/**
 * @file scene-extent.h
 * @brief Share one disclosure sample with the inspector without changing document history.
 */

#ifndef APP_SR3D_EVENT_SCENE_EXTENT_H
#define APP_SR3D_EVENT_SCENE_EXTENT_H

namespace XOS::Sr3d::Detail {

/**
 * @brief Interpolate between two natural heights in logical points on this window only.
 */
struct SceneExtent {
    /**
     * @brief Closed and open panel heights, with a normalized eased fraction between them.
     */
    float closed_, open_, fraction_;
};
}

#endif
