/**
 * @file quick-play.cc
 * @brief Plays local and remote audio together in one device context.
 */

#include <components/av/audio/audio.h>

#include <chrono>
#include <exception>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <thread>

namespace {

/**
 * @brief Check whether a voice is queued, paused, or playing.
 * @param status Current voice snapshot.
 * @return True while the voice remains active.
 */
bool IsActive(const std::optional<XOS::AudioProgress>& status) {
    using State = XOS::AudioProgress::State;
    if (!status) {
        return false;
    }
    if (status->state_ == State::FAILED && status->error_) {
        std::rethrow_exception(status->error_);
    }
    return status->state_ == State::BUFFERING || status->state_ == State::PAUSED ||
           status->state_ == State::PLAYING;
}

}  // namespace

/**
 * @brief Start one output device and mix the two supplied tracks.
 * @param argc Number of command-line arguments.
 * @param argv Local file and absolute HTTP(S) URL.
 * @return Zero when both tracks finish.
 */
int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "Usage: audio_quick_play FILE HTTP_URL\n";
        return 2;
    }

    try {
        XOS::AudioContext audio;
        auto              ready  = audio.StartAsync();
        const auto        local  = audio.PlayFile(argv[1], {.gain_ = 0.6f});
        const auto        remote = audio.PlayUrl(argv[2], {.gain_ = 0.4f, .start_paused_ = true});
        if (local == XOS::kInvalidAudioVoice || !audio.Resume(remote)) {
            throw std::runtime_error("Could not start both audio tracks");
        }
        ready.get();
        for (;;) {
            const bool localActive  = IsActive(audio.Status(local));
            const bool remoteActive = IsActive(audio.Status(remote));
            if (!localActive && !remoteActive) {
                return 0;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
