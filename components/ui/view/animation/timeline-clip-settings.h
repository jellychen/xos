/**
 * @file timeline-clip-settings.h
 * @brief Stores one timeline batch's property and timing configuration.
 */

#ifndef NXR_UI_VIEW_ANIMATION_TIMELINE_CLIP_SETTINGS_H
#define NXR_UI_VIEW_ANIMATION_TIMELINE_CLIP_SETTINGS_H

#include "animation-options.h"
#include "animation-values.h"

namespace XOS::UI::Detail {

/**
 * @brief Owns the configuration shared by all targets of one Timeline::Add call.
 */
struct TimelineClipSettings {
    /**
     * @brief Endpoints and optional keyframes captured when the batch was added.
     */
    AnimationValues values_;

    /**
     * @brief Playback settings shared by the batch.
     */
    AnimationOptions options_;
};

}

#endif
