/**
 * @file cloud-play.cc
 * @brief Streams an HTTP(S) audio file to the default playback device.
 */

#include <components/av/audio/audio.h>

#include <chrono>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <thread>

/**
 * @brief Play the supplied cloud track and destroy its voice when playback completes.
 * @param argc Number of command-line arguments.
 * @param argv Absolute HTTP(S) URL to the encoded audio.
 * @return Zero when playback reaches the end of the track.
 */
int main(int argc, char** argv) {
    const auto url = argc == 2 ? std::string_view(argv[1]) : std::string_view{};
    if (!url.starts_with("https://") && !url.starts_with("http://")) {
        std::cerr << "Usage: audio_cloud_play HTTP_URL\n";
        return 2;
    }

    try {
        using State = XOS::AudioProgress::State;
        XOS::AudioContext audio;
        auto              ready = audio.StartAsync();
        const auto        voice = audio.PlayUrl(url, {.gain_ = 0.6f});
        if (voice == XOS::kInvalidAudioVoice) {
            throw std::runtime_error("Could not queue cloud audio");
        }
        ready.get();

        // The worker downloads and decodes while the native output consumes the mix.
        while (const auto status = audio.Status(voice)) {
            if (status->error_) {
                std::rethrow_exception(status->error_);
            }
            if (status->state_ == State::FINISHED) {
                audio.Destroy(voice);
                std::cout << "Playback finished\n";
                return 0;
            }
            if (status->state_ == State::FAILED || status->state_ == State::STOPPED) {
                break;
            }
            if (audio.DeviceStatus().state_ == XOS::AudioDeviceStatus::State::FAILED) {
                throw std::runtime_error("Audio output failed during playback");
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        throw std::runtime_error("Cloud audio ended before playback completed");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
