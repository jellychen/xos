/**
 * @file playback-smoke-test.cc
 * @brief Links the public audio API and checks playback on a target platform.
 */

#include <components/audio/audio.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

using namespace std::chrono_literals;
using State = XOS::AudioProgress::State;

/**
 * @brief Decode a generated clip or a short HTTP resource and observe its terminal playhead.
 * @param device Whether to submit the generated clip to the default output at zero gain.
 * @param url Optional HTTP(S) source for the offline mix.
 */
void CheckPlayback(bool device, std::string_view url) {
    constexpr auto     kFrames   = XOS::kAudioSampleRate / 5;
    constexpr auto     kDuration = static_cast<double>(kFrames) / XOS::kAudioSampleRate;
    XOS::AudioProgress progress;
    XOS::AudioContext  audio(1);
    if (device) {
        audio.StartAsync().get();
    }
    const XOS::AudioPlayOptions options{
        .gain_        = device ? 0.0f : 1.0f,
        .on_progress_ = [&](const XOS::AudioProgress& update) { progress = update; },
    };
    auto voice = XOS::kInvalidAudioVoice;
    if (url.empty()) {
        std::vector<float>     samples(kFrames * XOS::kAudioChannelCount, 0.25f);
        std::vector<std::byte> wav;
        XOS::AudioWriter       writer(wav, {.format_ = "wav"});
        writer.Write(samples);
        writer.Finish();
        voice = audio.PlayMemory(std::move(wav), options);
    } else {
        voice = audio.PlayUrl(url, options);
    }
    if (voice == XOS::kInvalidAudioVoice) {
        throw std::runtime_error("Could not start audio playback");
    }

    bool       renderedSignal = false;
    const auto deadline       = std::chrono::steady_clock::now() + 5s;
    while (progress.state_ != State::FINISHED && progress.state_ != State::STOPPED &&
           progress.state_ != State::FAILED && std::chrono::steady_clock::now() < deadline) {
        if (!device) {
            std::array<float, 512> output{};
            audio.Mixer().Render(output);
            renderedSignal |= std::any_of(
                output.begin(), output.end(), [](float sample) { return sample > 0.24f; });
        }
        audio.DispatchProgress();
        std::this_thread::sleep_for(5ms);
    }
    if (progress.error_) {
        std::rethrow_exception(progress.error_);
    }
    if (progress.state_ != State::FINISHED || progress.position_ <= 0 ||
        (url.empty() && std::abs(progress.position_ - kDuration) > 0.5 / XOS::kAudioSampleRate)) {
        throw std::runtime_error("Playback did not finish at the expected position");
    }
    if (device) {
        if (audio.Mixer().Stats().device_blocks_ == 0 ||
            audio.DeviceStatus().state_ != XOS::AudioDeviceStatus::State::RUNNING) {
            throw std::runtime_error("The native backend did not render audio");
        }
        audio.StopAsync().get();
    } else if (url.empty() && !renderedSignal) {
        throw std::runtime_error("Offline playback did not produce the expected PCM");
    }
}

}  // namespace

/**
 * @brief Run the SDK playback check with an optional native device or HTTP source.
 * @param argc Number of command-line arguments.
 * @param argv Optional --device or --url URL arguments.
 * @return Zero when playback reaches its expected terminal state.
 */
int main(int argc, char** argv) {
    const bool device = argc == 2 && std::string_view(argv[1]) == "--device";
    const auto url = argc == 3 && std::string_view(argv[1]) == "--url" ? std::string_view(argv[2])
                                                                       : std::string_view{};
    if (argc != 1 && !device && url.empty()) {
        std::cerr << "Usage: audio_playback_smoke [--device | --url URL]\n";
        return 2;
    }
    try {
        CheckPlayback(device, url);
        std::cout << (device ? "Native playback passed\n" : "Offline playback passed\n");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
