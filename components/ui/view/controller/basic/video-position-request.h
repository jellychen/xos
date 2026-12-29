/**
 * @file video-position-request.h
 * @brief Describe a pending timeline seek and its completion event.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_BASIC_VIDEO_POSITION_REQUEST_H
#define XOS_UI_VIEW_CONTROLLER_BASIC_VIDEO_POSITION_REQUEST_H

#include "video-view.h"

namespace XOS::UI::Detail {

/**
 * @brief Describe a pending timeline seek and its completion event.
 */
struct VideoPositionRequest {
    /**
     * @brief Source position requested by the user.
     */
    AV::MediaTime time_;

    /**
     * @brief Keep audio suspended for this position.
     */
    bool scrub_;

    /**
     * @brief Distinguish stop and replay from ordinary seeks.
     */
    VideoView::Event completion_{VideoView::Event::SEEKED};
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_VIEW_CONTROLLER_BASIC_VIDEO_POSITION_REQUEST_H
