/**
 * @file state.h
 * @brief Describes the lifetime of a WebRTC transport.
 */

#ifndef XOS_RTC_STATE_H
#define XOS_RTC_STATE_H

namespace XOS::Rtc {

/**
 * @brief Transport status for the current session.
 */
enum class State {
    /**
     * @brief Waiting for signaling to begin.
     */
    NEW,
    /**
     * @brief Negotiating or establishing connectivity.
     */
    CONNECTING,
    /**
     * @brief Media transport is established.
     */
    CONNECTED,
    /**
     * @brief Transport is interrupted and WebRTC may recover it.
     */
    DISCONNECTED,
    /**
     * @brief Transport failed. Open a new session to retry.
     */
    FAILED,
    /**
     * @brief Transport has closed.
     */
    CLOSED
};

}

#endif
