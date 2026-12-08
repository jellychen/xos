/**
 * @file fd-audio-output.cc
 * @brief Plays audio through OSS or the NetBSD audio device.
 */

#if defined(__FreeBSD__) || defined(__DragonFly__) || defined(__NetBSD__)

#include "../audio-output.h"
#include "../../audio-format.h"

#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#if defined(__NetBSD__)
#include <sys/audioio.h>
#else
#include <sys/soundcard.h>
#endif
#include <unistd.h>

#include <array>
#include <atomic>
#include <bit>
#include <cerrno>
#include <chrono>
#include <stdexcept>
#include <system_error>
#include <thread>

namespace XOS::Detail {
namespace {

#if defined(__NetBSD__)
/**
 * @brief NetBSD's default PCM device and flush request.
 */
constexpr const char* kDevice = "/dev/audio";
constexpr auto        kFlush  = AUDIO_FLUSH;

/**
 * @brief Set and verify the NetBSD PCM mode for signed stereo samples.
 * @param device Native audio file descriptor.
 */
void Configure(int device) {
    constexpr auto kEncoding = std::endian::native == std::endian::little
                                   ? AUDIO_ENCODING_SLINEAR_LE
                                   : AUDIO_ENCODING_SLINEAR_BE;
    audio_info     settings;
    AUDIO_INITINFO(&settings);
    settings.play.sample_rate = kAudioSampleRate;
    settings.play.channels    = kAudioChannelCount;
    settings.play.precision   = 16;
    settings.play.encoding    = kEncoding;
    settings.play.pause       = 0;
    if (ioctl(device, AUDIO_SETINFO, &settings) < 0 ||
        ioctl(device, AUDIO_GETINFO, &settings) < 0) {
        throw std::system_error(errno, std::generic_category(), "Configure NetBSD audio");
    }
    if (settings.play.sample_rate != kAudioSampleRate ||
        settings.play.channels != kAudioChannelCount || settings.play.precision != 16 ||
        (settings.play.encoding != kEncoding && settings.play.encoding != AUDIO_ENCODING_SLINEAR)) {
        throw std::runtime_error("NetBSD audio returned an incompatible PCM format");
    }
}
#else
/**
 * @brief Default OSS device and playback flush request.
 */
constexpr const char* kDevice = "/dev/dsp";
constexpr auto        kFlush  = SNDCTL_DSP_RESET;

/**
 * @brief Set and verify a single OSS PCM parameter.
 * @param device Native audio file descriptor.
 * @param request OSS configuration command.
 * @param value Requested parameter.
 */
void SetPcm(int device, unsigned long request, int value) {
    auto accepted = value;
    if (ioctl(device, request, &accepted) < 0) {
        throw std::system_error(errno, std::generic_category(), "Configure OSS audio");
    }
    if (accepted != value) {
        throw std::runtime_error("OSS audio returned an incompatible PCM format");
    }
}

/**
 * @brief Configure the OSS device for signed stereo samples at the common mixer rate.
 * @param device Native audio file descriptor.
 */
void Configure(int device) {
    // Prefer four 2 KiB fragments. Drivers may provide a different queue size.
    int fragments = (4 << 16) | 11;
    (void)ioctl(device, SNDCTL_DSP_SETFRAGMENT, &fragments);
    SetPcm(
        device,
        SNDCTL_DSP_SETFMT,
        std::endian::native == std::endian::little ? AFMT_S16_LE : AFMT_S16_BE);
    SetPcm(device, SNDCTL_DSP_CHANNELS, static_cast<int>(kAudioChannelCount));
    SetPcm(device, SNDCTL_DSP_SPEED, kAudioSampleRate);
}
#endif

/**
 * @brief Owns the BSD playback descriptor and its bounded submission loop.
 */
class FdAudioOutput final : public AudioOutput {
public:

    /**
     * @brief Borrow the mix state until playback is shut down.
     * @param mixer Mixer kept alive by the audio context.
     * @param nativeError Destination for asynchronous playback faults.
     */
    FdAudioOutput(AudioMixer& mixer, std::atomic<int>& nativeError) noexcept
        : AudioOutput(mixer, nativeError) {
    }

    /**
     * @brief Stop submitting samples and discard queued hardware data before closing.
     */
    ~FdAudioOutput() override {
        if (worker_.joinable()) {
            stopping_.store(true, std::memory_order_relaxed);
            worker_.join();
            (void)ioctl(device_, kFlush);
        }
        if (device_ >= 0) {
            close(device_);
        }
    }

    /**
     * @brief Open the default route and start writing PCM when the device accepts data.
     */
    void Start() {
        device_ = open(kDevice, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
        if (device_ < 0) {
            throw std::system_error(errno, std::generic_category(), "Open BSD audio");
        }
        Configure(device_);
        worker_ = std::thread([this] { Run(); });
    }

private:

    /**
     * @brief Render on demand and keep any outstanding bytes across partial writes.
     */
    void Run() noexcept {
        std::array<std::int16_t, 512 * kAudioChannelCount> samples;
        std::span<const std::byte>                         pending;
        while (!stopping_.load(std::memory_order_relaxed)) {
            pollfd     descriptor{device_, POLLOUT, 0};
            const auto ready = poll(&descriptor, 1, 20);
            if (ready < 0 && errno != EINTR) {
                ReportFailure(errno);
                return;
            }
            if (ready <= 0 || stopping_.load(std::memory_order_relaxed)) {
                continue;
            }
            if ((descriptor.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
                ReportFailure(EIO);
                return;
            }
            if ((descriptor.revents & POLLOUT) == 0) {
                continue;
            }
            if (pending.empty()) {
                Mix(samples);
                pending = std::as_bytes(std::span(samples));
            }
            const auto submitted = write(device_, pending.data(), pending.size());
            if (submitted > 0) {
                ReportSubmission();
                pending = pending.subspan(static_cast<std::size_t>(submitted));
            } else if (submitted == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            } else if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK) {
                ReportFailure(errno);
                return;
            }
        }
    }

    /**
     * @brief Default audio device, submission thread, and its shutdown signal.
     */
    int               device_{-1};
    std::atomic<bool> stopping_{false};
    std::thread       worker_;
};

}  // namespace

/**
 * @brief Start native PCM playback on FreeBSD, DragonFly BSD, or NetBSD.
 * @param mixer Mixer kept alive by the audio context.
 * @param nativeError Destination for asynchronous playback faults.
 * @return Running BSD audio device.
 */
std::unique_ptr<AudioOutput> AudioOutput::Open(AudioMixer& mixer, std::atomic<int>& nativeError) {
    auto output = std::make_unique<FdAudioOutput>(mixer, nativeError);
    output->Start();
    return output;
}

}  // namespace XOS::Detail

#endif
