/**
 * @file video-active-preview.h
 * @brief Cancel obsolete video seek previews without interrupting playback.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_BASIC_VIDEO_ACTIVE_PREVIEW_H
#define XOS_UI_VIEW_CONTROLLER_BASIC_VIDEO_ACTIVE_PREVIEW_H

#include "video-view.h"
#include "common/thread/stop-source.h"

namespace XOS::UI::Detail {

/**
 * @brief Cancel obsolete video seek previews without interrupting playback.
 */
struct VideoActivePreview {
    /**
     * @brief Playback position associated with this request.
     */
    AV::MediaTime time_;

    /**
     * @brief Cancellation source for outstanding asynchronous work.
     */
    Common::StopSource stop_;

    /**
     * @brief Recheck cancellation after a just-started range read.
     */
    bool deferred_{};
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_VIEW_CONTROLLER_BASIC_VIDEO_ACTIVE_PREVIEW_H
