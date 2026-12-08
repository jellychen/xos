/**
 * @file audio-output.cc
 * @brief Sends mixed audio to the Linux default ALSA device.
 */

#include "../audio-output.h"
#include "../../audio-format.h"

#include <alsa/asoundlib.h>

#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <stdexcept>
#include <string>
#include <thread>

namespace XOS::Detail {
namespace {

/**
 * @brief Owns the ALSA PCM handle and its bounded playback worker.
 */
class AlsaOutput final : public AudioOutput {
public:

    /**
     * @brief Store the mixer reference before opening ALSA.
     * @param mixer Mixer kept alive by the audio context.
     * @param nativeError Controller slot for runtime device failures.
     */
    AlsaOutput(AudioMixer& mixer, std::atomic<int>& nativeError) noexcept
        : AudioOutput(mixer, nativeError) {
    }

    /**
     * @brief Join the audio worker before closing its PCM device.
     */
    ~AlsaOutput() override {
        if (worker_.joinable()) {
            stopping_.store(true, std::memory_order_relaxed);
            worker_.join();
        }
        if (pcm_) {
            snd_pcm_drop(pcm_);
            snd_pcm_close(pcm_);
        }
    }

    /**
     * @brief Open the default PCM device and start the write loop.
     */
    void Start() {
        // Nonblocking writes allow teardown to join even when playback has stalled.
        auto status = snd_pcm_open(&pcm_, "default", SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK);
        if (status < 0) {
            ReportFailure(status);
            throw std::runtime_error(
                std::string("Could not open ALSA playback: ") + snd_strerror(status));
        }
        status                   = Configure(SND_PCM_FORMAT_FLOAT);
        const bool floatingPoint = status >= 0;
        if (!floatingPoint) {
            // Hardware devices can reject float PCM. Reopen to discard partial ALSA settings.
            snd_pcm_close(pcm_);
            pcm_   = nullptr;
            status = snd_pcm_open(&pcm_, "default", SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK);
            if (status >= 0) {
                status = Configure(SND_PCM_FORMAT_S16);
            }
        }
        if (status < 0) {
            ReportFailure(status);
            throw std::runtime_error(
                std::string("ALSA playback setup failed: ") + snd_strerror(status));
        }

        worker_ = std::thread([this, floatingPoint] {
            if (floatingPoint) {
                Run<float>();
            } else {
                Run<std::int16_t>();
            }
        });
    }

private:

    /**
     * @brief Configure the ALSA stream with the requested PCM sample representation.
     * @param format Native-endian sample format.
     * @return ALSA configuration result.
     */
    int Configure(snd_pcm_format_t format) {
        return snd_pcm_set_params(
            pcm_,
            format,
            SND_PCM_ACCESS_RW_INTERLEAVED,
            kAudioChannelCount,
            kAudioSampleRate,
            1,
            40000);
    }

    /**
     * @brief Render and write small blocks, preserving partial submissions.
     * @tparam Sample Negotiated native PCM sample type.
     */
    template <typename Sample>
    void Run() noexcept {
        // Keep only one pending block and do not render new frames while it is pending.
        constexpr std::size_t                            kFrames = 512;
        std::array<Sample, kFrames * kAudioChannelCount> samples;
        auto                                             offset = kFrames;
        while (!stopping_.load(std::memory_order_relaxed)) {
            if (offset == kFrames) {
                Mix(samples);
                offset = 0;
            }
            const auto frames = snd_pcm_writei(
                pcm_, samples.data() + offset * kAudioChannelCount, kFrames - offset);
            if (frames > 0) {
                ReportSubmission();
                offset += static_cast<std::size_t>(frames);
            } else if (frames == -EPIPE) {
                // Recover an underrun without re-rendering the outstanding part of the block.
                const auto prepared = snd_pcm_prepare(pcm_);
                if (prepared < 0) {
                    ReportFailure(prepared);
                    return;
                }
            } else if (frames == -ESTRPIPE) {
                // Try to resume after system suspend without waiting inside ALSA recovery.
                const auto resumed = snd_pcm_resume(pcm_);
                if (resumed == -EAGAIN) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                } else if (resumed < 0) {
                    const auto prepared = snd_pcm_prepare(pcm_);
                    if (prepared < 0) {
                        ReportFailure(prepared);
                        return;
                    }
                }
            } else if (frames == 0 || frames == -EAGAIN || frames == -EINTR) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            } else {
                ReportFailure(static_cast<int>(frames));
                return;
            }
        }
    }

    /**
     * @brief ALSA handle kept alive until the worker has stopped.
     */
    snd_pcm_t* pcm_{nullptr};

    /**
     * @brief ALSA submission thread and its shutdown signal.
     */
    std::atomic<bool> stopping_{false};
    std::thread       worker_;
};

}  // namespace

/**
 * @brief Open the default ALSA playback device.
 * @param mixer Mixer kept alive for the entire output lifetime.
 * @param nativeError Controller slot for runtime device failures.
 * @return Ownership of the running device.
 */
std::unique_ptr<AudioOutput> AudioOutput::Open(AudioMixer& mixer, std::atomic<int>& nativeError) {
    auto output = std::make_unique<AlsaOutput>(mixer, nativeError);
    output->Start();
    return output;
}

}  // namespace XOS::Detail
