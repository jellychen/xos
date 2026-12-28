/**
 * @file frame-view.h
 * @brief Request a view fit without exposing a renderer or changing the selection.
 */

#ifndef APP_SR3D_EVENT_FRAME_VIEW_H
#define APP_SR3D_EVENT_FRAME_VIEW_H

namespace XOS::Sr3d::Detail {

/**
 * @brief Request a single camera gesture for the current selection or all visible geometry.
 */
struct FrameView {
    /**
     * @brief Include all visible objects, ignoring the active component domain.
     */
    bool all_ = false;
    /** @brief Fit the first lettering in a blank document without creating a camera undo step. */
    bool initial_text_ = false;
    bool face_normal_ = false;
    /** @brief First mesh in an empty workspace. Preserve the current viewing direction. */
    bool first_mesh_ = false;
    /** @brief Additional space around the fitted geometry for tools and creation. */
    float margin_ = 1.f;
};

}

#endif
