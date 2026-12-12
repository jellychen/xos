/**
 * @file options.h
 * @brief Selects media and receives incoming frames and messages.
 */

#ifndef XOS_RTC_OPTIONS_H
#define XOS_RTC_OPTIONS_H

#include "ice-server.h"
#include "state.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace XOS::Rtc {

/**
 * @brief Session configuration copied by Open. Callbacks may run concurrently on native threads.
 * @details Copy borrowed data before returning. Callbacks must return promptly, must not
 * throw, and must post any session calls or destruction to the owning thread.
 */
struct Options {
    /**
     * @brief Select a reliable data connection without voice or camera tracks.
     * @return Configurable data-only settings.
     */
    [[nodiscard]] static Options DataOnly() {
        Options options;
        options.audio_ = false;
        options.video_ = false;
        return options;
    }

    /**
     * @brief Select microphone and speaker audio for a voice call.
     * @return Configurable audio-only settings.
     */
    [[nodiscard]] static Options VoiceCall() {
        Options options;
        options.data_  = false;
        options.video_ = false;
        return options;
    }

    /**
     * @brief Select microphone, speaker and camera for a video call.
     * @return Configurable audio and video settings.
     */
    [[nodiscard]] static Options VideoCall() {
        Options options;
        options.data_ = false;
        return options;
    }

    /**
     * @brief Enable a bidirectional reliable ordered binary channel.
     */
    bool data_ = true;
    /**
     * @brief Enable bidirectional mono PCM audio.
     */
    bool audio_ = true;
    /**
     * @brief Enable bidirectional BGRA video.
     */
    bool video_ = true;
    /**
     * @brief Include loopback ICE candidates when both applications run on the same host.
     */
    bool include_loopback_ = false;
    /**
     * @brief Gather local candidates by default. Supply a TURN service for relayed connectivity.
     */
    std::vector<IceServer> servers_;
    /**
     * @brief Maximum duration of each negotiation operation, including candidate gathering.
     */
    std::chrono::milliseconds timeout_{15000};
    /**
     * @brief Receives one complete binary message. Bytes are valid until return.
     */
    std::function<void(std::span<const std::uint8_t>)> on_data_;
    /**
     * @brief Receives upright packed BGRA pixels, width and height. Pixels are valid until return.
     */
    std::function<void(std::span<const std::uint8_t>, int, int)> on_video_;

    /**
     * @brief Receives transport transitions on the signaling worker, including during setup.
     * @details Queue UI updates onto the application thread. The callback may also run during
     * destruction, so captures must remain valid until the session has been released.
     */
    std::function<void(State)> on_state_;
};

}

#endif
