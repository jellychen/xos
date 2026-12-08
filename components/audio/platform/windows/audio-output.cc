/**
 * @file audio-output.cc
 * @brief Queues mixed PCM to the Windows default output device.
 */

#include "../audio-output.h"
#include "../../audio-format.h"

#include <windows.h>
#include <mmsystem.h>

#include <array>
#include <stdexcept>
#include <string>
#include <thread>

namespace XOS::Detail {
namespace {

/**
 * @brief Owns queued WinMM buffers and their playback worker.
 */
class WindowsOutput final : public AudioOutput {
public:

    /**
     * @brief Prepare a Windows device owner.
     * @param mixer Mixer that supplies playback samples.
     * @param nativeError Controller slot for runtime device failures.
     */
    WindowsOutput(AudioMixer& mixer, std::atomic<int>& nativeError) noexcept
        : AudioOutput(mixer, nativeError) {
    }

    /**
     * @brief Stop the writer and reclaim buffers after the device releases them.
     */
    ~WindowsOutput() override {
        if (worker_.joinable()) {
            SetEvent(stop_);
            worker_.join();
        }
        if (device_) {
            waveOutReset(device_);
            for (auto& header : headers_) {
                if ((header.dwFlags & WHDR_PREPARED) != 0) {
                    waveOutUnprepareHeader(device_, &header, sizeof(header));
                }
            }
            waveOutClose(device_);
        }
        if (ready_) {
            CloseHandle(ready_);
        }
        if (stop_) {
            CloseHandle(stop_);
        }
    }

    /**
     * @brief Open the default device, prepare buffers, and start the submission loop.
     */
    void Start() {
        // Wait on device completion or explicit shutdown without doing work in a WinMM callback.
        ready_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!ready_) {
            ReportFailure(static_cast<int>(GetLastError()));
            throw std::runtime_error("Could not create the Windows audio completion event");
        }
        stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!stop_) {
            ReportFailure(static_cast<int>(GetLastError()));
            throw std::runtime_error("Could not create the Windows audio shutdown event");
        }

        // WinMM accepts this canonical 16-bit format through the system mapper.
        WAVEFORMATEX format{};
        format.wFormatTag      = WAVE_FORMAT_PCM;
        format.nChannels       = kAudioChannelCount;
        format.nSamplesPerSec  = kAudioSampleRate;
        format.wBitsPerSample  = 16;
        format.nBlockAlign     = format.nChannels * sizeof(std::int16_t);
        format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;
        const auto opened      = waveOutOpen(
            &device_, WAVE_MAPPER, &format, reinterpret_cast<DWORD_PTR>(ready_), 0, CALLBACK_EVENT);
        if (opened != MMSYSERR_NOERROR) {
            ReportFailure(static_cast<int>(opened));
            throw std::runtime_error(
                "Could not open Windows audio output: " + std::to_string(opened));
        }

        // Keep samples and headers at fixed addresses for the life of the device.
        for (std::size_t index = 0; index < headers_.size(); ++index) {
            auto& header          = headers_[index];
            header.lpData         = reinterpret_cast<char*>(samples_[index].data());
            header.dwBufferLength = static_cast<DWORD>(sizeof(samples_[index]));
            const auto prepared   = waveOutPrepareHeader(device_, &header, sizeof(header));
            if (prepared != MMSYSERR_NOERROR) {
                ReportFailure(static_cast<int>(prepared));
                throw std::runtime_error(
                    "Could not prepare Windows audio buffer: " + std::to_string(prepared));
            }
        }

        worker_ = std::thread([this] { Run(); });
    }

private:

    /**
     * @brief Refill all returned buffers after the driver signals completion.
     */
    void Run() noexcept {
        // Start with each prepared buffer available, then refill only driver-owned returns.
        const HANDLE events[]{stop_, ready_};
        for (;;) {
            for (std::size_t index = 0; index < headers_.size(); ++index) {
                auto& header = headers_[index];
                if ((header.dwFlags & WHDR_INQUEUE) == 0) {
                    Mix(samples_[index]);
                    const auto status = waveOutWrite(device_, &header, sizeof(header));
                    if (status != MMSYSERR_NOERROR) {
                        ReportFailure(static_cast<int>(status));
                        return;
                    }
                    ReportSubmission();
                }
            }

            // If shutdown and completion are both signaled, the lower stop index wins.
            const auto signaled = WaitForMultipleObjects(2, events, FALSE, 3000);
            if (signaled != WAIT_OBJECT_0 + 1) {
                if (signaled != WAIT_OBJECT_0) {
                    const auto error = signaled == WAIT_FAILED ? GetLastError() : ERROR_TIMEOUT;
                    ReportFailure(static_cast<int>(error));
                }
                return;
            }
        }
    }

    /**
     * @brief Samples and native headers for three small queued audio blocks.
     */
    std::array<std::array<std::int16_t, 512 * kAudioChannelCount>, 3> samples_{};
    std::array<WAVEHDR, 3>                                            headers_{};

    /**
     * @brief Native playback stream and driver completion and shutdown events.
     */
    HWAVEOUT device_{nullptr};
    HANDLE   ready_{nullptr};
    HANDLE   stop_{nullptr};

    /**
     * @brief Worker that owns buffer refills.
     */
    std::thread worker_;
};

}  // namespace

/**
 * @brief Open the Windows multimedia default output device.
 * @param mixer Mixer kept alive as long as the native device.
 * @param nativeError Controller slot for runtime device failures.
 * @return Ownership of the running device.
 */
std::unique_ptr<AudioOutput> AudioOutput::Open(AudioMixer& mixer, std::atomic<int>& nativeError) {
    auto output = std::make_unique<WindowsOutput>(mixer, nativeError);
    output->Start();
    return output;
}

}  // namespace XOS::Detail
