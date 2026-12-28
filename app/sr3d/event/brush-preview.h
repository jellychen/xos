/**
 * @file brush-preview.h
 * @brief Share a transient brush value within a single window.
 */
#ifndef APP_SR3D_EVENT_BRUSH_PREVIEW_H
#define APP_SR3D_EVENT_BRUSH_PREVIEW_H

#include "command.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Preview only. The action channel carries the final history entry.
 */
struct BrushPreview {
    /**
     * @brief Radius in logical pixels or strength as an integer percentage.
     */
    Command command_;
    int     value_;

    /**
     * @brief Only the adjustment dial may own the brush outline while active.
     */
    bool active_;

    /**
     * @brief Latest canvas-local pen position for restoring the outline on dismissal.
     */
    float x_ = -1;
    float y_ = -1;
};

}

#endif
