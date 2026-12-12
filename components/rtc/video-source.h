/**
 * @file video-source.h
 * @brief Publishes application camera frames as a WebRTC track.
 */

#ifndef XOS_RTC_VIDEO_SOURCE_H
#define XOS_RTC_VIDEO_SOURCE_H

#include "native-api.h"

#include <media/base/video_broadcaster.h>
#include <pc/video_track_source.h>

namespace XOS::Rtc::Detail {

/**
 * @brief A local camera source feeding the negotiated encoder.
 */
class VideoSource : public webrtc::VideoTrackSource {
public:

    /**
     * @brief Mark the camera track as live on the signaling thread.
     */
    VideoSource() : VideoTrackSource(false) {
        SetState(kLive);
    }

    /**
     * @brief Deliver a timestamped frame to every encoder sink.
     * @param frame Frame with reference-counted planes.
     */
    void Publish(const webrtc::VideoFrame& frame) {
        broadcaster_.OnFrame(frame);
    }

private:

    /**
     * @brief Expose the broadcaster to the track base.
     * @return Borrowed source valid until track destruction.
     */
    NativeRtc::VideoSourceInterface<webrtc::VideoFrame>* source() override {
        return &broadcaster_;
    }

    /**
     * @brief Owns sink registrations across the camera and worker threads.
     */
    NativeRtc::VideoBroadcaster broadcaster_;
};

}

#endif
