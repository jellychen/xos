/**
 * @file playback-notify.h
 * @brief Isolates application observers from playback outcomes on every backend.
 */

#ifndef XOS_AV_VIDEO_PLAYBACK_NOTIFY_H
#define XOS_AV_VIDEO_PLAYBACK_NOTIFY_H

#include "video-player.h"

namespace XOS::AV::Detail {

/**
 * @brief Deliver a borrowed event without changing the operation's result.
 * @param callback Optional application observer.
 * @param event Valid only during notification.
 */
inline void Notify(
    const VideoPlaybackCallback& callback,
    const VideoPlaybackEvent&    event) noexcept {
    if (!callback) {
        return;
    }
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
        callback(event);
    } catch (...) {
        /*
         * Observer failures must not suppress a subsequent error event.
         */
    }
#else
    callback(event);
#endif
}

}  // namespace XOS::AV::Detail

#endif
