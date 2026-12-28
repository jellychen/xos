/**
 * @file lens-aspect.h
 * @brief Update retained optical readouts when a timeline resize changes the active image.
 */

#ifndef APP_SR3D_EVENT_LENS_ASPECT_H
#define APP_SR3D_EVENT_LENS_ASPECT_H

namespace XOS::Sr3d::Detail {

/**
 * @brief A layout notification independent of camera edits and navigation history.
 */
struct LensAspect {
    /**
     * @brief Positive logical image width divided by height.
     */
    float aspect_;
};

}

#endif
