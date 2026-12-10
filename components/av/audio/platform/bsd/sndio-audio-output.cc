/**
 * @file sndio-audio-output.cc
 * @brief Plays audio through the default sndio device on OpenBSD.
 */

#if defined(__OpenBSD__)

#include "../audio-output.h"
#include "../../audio-format.h"

#include <poll.h>
#include <sndio.h>

#include <array>
#include <atomic>
#include <bit>
#include <cerrno>
#include <stdexcept>
#include <thread>
#include <vector>

namespace XOS::Detail {
namespace {

/**
 * @brief Owns a nonblocking sndio stream and its PCM submission thread.
 */
class SndioAudioOutput final : public AudioOutput {
public:

    /**
     * @brief Borrow the mix state until the stream is closed.
     * @param mixer Mixer kept alive by the audio context.
     * @param nativeError Destination for asynchronous playback faults.
     */
    SndioAudioOutput(AudioMixer& mixer, std::atomic<int>& nativeError) noexcept
        : AudioOutput(mixer, nativeError) {
    }

    /**
     * @brief Stop writing and discard queued data before releasing sndio resources.
     */
    ~SndioAudioOutput() override {
        if (worker_.joinable()) {
            stopping_.store(true, std::memory_order_relaxed);
            worker_.join();
        }
        if (device_) {
            if (started_) {
                sio_flush(device_);
            }
            sio_close(device_);
        }
    }

    /**
     * @brief Configure signed stereo PCM and start the default playback route.
     */
    void Start() {
        device_ = sio_open(SIO_DEVANY, SIO_PLAY, 1);
        if (!device_) {
            throw std::runtime_error("Could not open the default sndio playback device");
        }
        sio_par settings;
        sio_initpar(&settings);
        settings.bits     = 16;
        settings.bps      = sizeof(std::int16_t);
        settings.sig      = 1;
        settings.le       = std::endian::native == std::endian::little;
        settings.pchan    = kAudioChannelCount;
        settings.rate     = kAudioSampleRate;
        settings.appbufsz = kAudioSampleRate / 25;
        if (!sio_setpar(device_, &settings) || !sio_getpar(device_, &settings)) {
            throw std::runtime_error("Could not configure sndio playback");
        }
        if (settings.bits != 16 || settings.bps != sizeof(std::int16_t) || settings.sig != 1 ||
            settings.le != (std::endian::native == std::endian::little) ||
            settings.pchan != kAudioChannelCount || settings.rate != kAudioSampleRate) {
            throw std::runtime_error("sndio returned an incompatible PCM format");
        }
        const auto count = sio_nfds(device_);
        if (count <= 0) {
            throw std::runtime_error("sndio provided no playback descriptors");
        }
        descriptors_.resize(static_cast<std::size_t>(count));
        if (!sio_start(device_)) {
            throw std::runtime_error("Could not start sndio playback");
        }
        started_ = true;
        worker_  = std::thread([this] { Run(); });
    }

private:

    /**
     * @brief Submit PCM only when sndio reports writable space.
     */
    void Run() noexcept {
        std::array<std::int16_t, 512 * kAudioChannelCount> samples;
        std::span<const std::byte>                         pending;
        while (!stopping_.load(std::memory_order_relaxed)) {
            const auto count = sio_pollfd(device_, descriptors_.data(), POLLOUT);
            if (count < 0 || sio_eof(device_)) {
                ReportFailure(EIO);
                return;
            }
            const auto ready = poll(descriptors_.data(), static_cast<nfds_t>(count), 20);
            if (ready < 0 && errno != EINTR) {
                ReportFailure(errno);
                return;
            }
            if (ready <= 0 || stopping_.load(std::memory_order_relaxed)) {
                continue;
            }
            const auto events = sio_revents(device_, descriptors_.data());
            if ((events & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
                ReportFailure(EIO);
                return;
            }
            if ((events & POLLOUT) == 0) {
                continue;
            }
            if (pending.empty()) {
                Mix(samples);
                pending = std::as_bytes(std::span(samples));
            }
            const auto written = sio_write(device_, pending.data(), pending.size());
            if (written != 0) {
                ReportSubmission();
                pending = pending.subspan(written);
            }
        }
    }

    /**
     * @brief Playback handle, poll descriptors, and state held until the worker exits.
     */
    sio_hdl*            device_{};
    std::vector<pollfd> descriptors_;
    bool                started_{};
    std::atomic<bool>   stopping_{false};
    std::thread         worker_;
};

}  // namespace

/**
 * @brief Open the default OpenBSD sndio playback device.
 * @param mixer Mixer kept alive by the audio context.
 * @param nativeError Destination for asynchronous playback faults.
 * @return Running OpenBSD audio device.
 */
std::unique_ptr<AudioOutput> AudioOutput::Open(AudioMixer& mixer, std::atomic<int>& nativeError) {
    auto output = std::make_unique<SndioAudioOutput>(mixer, nativeError);
    output->Start();
    return output;
}

}  // namespace XOS::Detail

#endif
