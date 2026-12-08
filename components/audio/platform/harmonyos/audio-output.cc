/**
 * @file audio-output.cc
 * @brief Feeds stereo PCM to the HarmonyOS native audio renderer.
 */

#include "../audio-output.h"
#include "../../audio-format.h"

#include <ohaudio/native_audiorenderer.h>
#include <ohaudio/native_audiostreambuilder.h>

#include <cstring>
#include <stdexcept>
#include <string>

namespace XOS::Detail {
namespace {

/**
 * @brief Owns a HarmonyOS playback renderer and callback.
 */
class HarmonyOutput final : public AudioOutput {
public:

    /**
     * @brief Prepare a renderer owner.
     * @param mixer Mixer that supplies playback samples.
     * @param nativeError Controller slot for runtime device failures.
     */
    HarmonyOutput(AudioMixer& mixer, std::atomic<int>& nativeError) noexcept
        : AudioOutput(mixer, nativeError) {
    }

    /**
     * @brief Stop and release the renderer before the callback state is destroyed.
     */
    ~HarmonyOutput() override {
        if (renderer_) {
            OH_AudioRenderer_Stop(renderer_);
            OH_AudioRenderer_Release(renderer_);
        }
    }

    /**
     * @brief Create a native stereo PCM music renderer and start playback.
     */
    void Start() {
        // The builder is only needed while creating the native renderer.
        OH_AudioStreamBuilder* builder = nullptr;
        CheckOutputStatus(OH_AudioStreamBuilder_Create(&builder, AUDIOSTREAM_TYPE_RENDERER));
        const auto release = [](OH_AudioStreamBuilder* owner) {
            OH_AudioStreamBuilder_Destroy(owner);
        };
        const std::unique_ptr<OH_AudioStreamBuilder, decltype(release)> owner(builder, release);
        CheckOutputStatus(OH_AudioStreamBuilder_SetSamplingRate(builder, kAudioSampleRate));
        CheckOutputStatus(OH_AudioStreamBuilder_SetChannelCount(builder, kAudioChannelCount));
        CheckOutputStatus(OH_AudioStreamBuilder_SetSampleFormat(builder, AUDIOSTREAM_SAMPLE_S16LE));
        CheckOutputStatus(
            OH_AudioStreamBuilder_SetEncodingType(builder, AUDIOSTREAM_ENCODING_TYPE_RAW));
        CheckOutputStatus(OH_AudioStreamBuilder_SetRendererInfo(builder, AUDIOSTREAM_USAGE_MUSIC));
        // The callback table carries both playback and error callbacks from API 10 onward.
        OH_AudioRenderer_Callbacks callbacks{};
        callbacks.OH_AudioRenderer_OnWriteData = WriteData;
        callbacks.OH_AudioRenderer_OnError     = OnError;
        CheckOutputStatus(OH_AudioStreamBuilder_SetRendererCallback(builder, callbacks, this));
        CheckOutputStatus(OH_AudioStreamBuilder_GenerateRenderer(builder, &renderer_));
        CheckOutputStatus(OH_AudioRenderer_Start(renderer_));
    }

private:

    /**
     * @brief Record and propagate a failed renderer operation.
     * @param status Returned OHAudio status.
     * @throws std::runtime_error If OHAudio returned an error.
     */
    void CheckOutputStatus(OH_AudioStream_Result status) {
        if (status != AUDIOSTREAM_SUCCESS) {
            ReportFailure(status);
            throw std::runtime_error(
                "OHAudio playback failed with status " + std::to_string(status));
        }
    }

    /**
     * @brief Fill an OHAudio-owned buffer with complete stereo frames.
     * @param renderer Renderer making the data request.
     * @param state Borrowed HarmonyOutput.
     * @param buffer Writable signed 16-bit PCM.
     * @param length Number of available bytes.
     * @return Zero, as required by the renderer callback table.
     */
    static std::int32_t
    WriteData(OH_AudioRenderer* renderer, void* state, void* buffer, std::int32_t length) noexcept {
        (void)renderer;

        if (length == 0) {
            return 0;
        }
        auto& output = *static_cast<HarmonyOutput*>(state);
        // Clear the buffer before returning if it cannot hold complete PCM frames.
        if (!buffer || length < 0 ||
            static_cast<std::size_t>(length) % (sizeof(std::int16_t) * kAudioChannelCount) != 0) {
            if (buffer && length > 0) {
                std::memset(buffer, 0, static_cast<std::size_t>(length));
            }
            output.ReportFailure(AUDIOSTREAM_ERROR_INVALID_PARAM);
            return 0;
        }
        output.Mix(
            std::span(
                static_cast<std::int16_t*>(buffer),
                static_cast<std::size_t>(length) / sizeof(std::int16_t)));
        output.ReportSubmission();
        return 0;
    }

    /**
     * @brief Publish OHAudio failures without touching the renderer on its callback thread.
     * @param renderer Renderer reporting the fault.
     * @param state Borrowed HarmonyOutput.
     * @param error OHAudio error code.
     * @return Zero, as required by the renderer callback table.
     */
    static std::int32_t
    OnError(OH_AudioRenderer* renderer, void* state, OH_AudioStream_Result error) noexcept {
        (void)renderer;
        static_cast<HarmonyOutput*>(state)->ReportFailure(static_cast<int>(error));
        return 0;
    }

    /**
     * @brief Renderer kept alive until its callbacks have stopped.
     */
    OH_AudioRenderer* renderer_{nullptr};
};

}  // namespace

/**
 * @brief Open the HarmonyOS default audio output route.
 * @param mixer Mixer that outlives the device.
 * @param nativeError Controller slot for runtime device failures.
 * @return Ownership of the running renderer.
 */
std::unique_ptr<AudioOutput> AudioOutput::Open(AudioMixer& mixer, std::atomic<int>& nativeError) {
    auto output = std::make_unique<HarmonyOutput>(mixer, nativeError);
    output->Start();
    return output;
}

}  // namespace XOS::Detail
