/**
 * @file audio-output.cc
 * @brief Plays mixed PCM on Android using Oboe's AAudio and OpenSL ES backends.
 */

#include "../audio-output.h"
#include "../../audio-format.h"

#include <oboe/AudioStream.h>
#include <oboe/AudioStreamBuilder.h>

#include <stdexcept>
#include <string>
#include <utility>

namespace XOS::Detail {
namespace {

class AndroidOutput;

/**
 * @brief Feeds the shared mixer during the lifetime of Oboe's PCM callback.
 */
struct AndroidCallbacks final : oboe::AudioStreamDataCallback {
    /**
     * @brief Borrow the output until Oboe has closed its data callback.
     * @param output Owner that renders PCM.
     */
    explicit AndroidCallbacks(AndroidOutput& output) noexcept;

    /**
     * @brief Fill a buffer in the application's negotiated PCM format.
     * @param stream Active Oboe stream.
     * @param data Destination owned by Oboe.
     * @param frames Number of complete frames to write.
     * @return Continue for a valid buffer or stop when Oboe presents invalid data.
     */
    oboe::DataCallbackResult
    onAudioReady(oboe::AudioStream* stream, void* data, std::int32_t frames) noexcept override;

    /**
     * @brief Output borrowed until the stream finishes closing its data callback.
     */
    AndroidOutput& output_;
};

/**
 * @brief Owns the selected Android output stream and its application callback.
 */
class AndroidOutput final : public AudioOutput {
public:

    /**
     * @brief Prepare an owner before opening the Oboe stream.
     * @param mixer Mixer kept alive by the audio context.
     * @param nativeError Controller slot used by the shared mixer.
     */
    AndroidOutput(AudioMixer& mixer, std::atomic<int>& nativeError)
        : AudioOutput(mixer, nativeError), callbacks_(std::make_shared<AndroidCallbacks>(*this)) {
    }

    /**
     * @brief Stop and close the stream before destroying the PCM callback's target.
     */
    ~AndroidOutput() override {
        if (stream_) {
            stream_->requestStop();
            stream_->close();
        }
    }

    /**
     * @brief Start 48 kHz stereo PCM, falling back to OpenSL ES when AAudio fails.
     * @throws std::runtime_error If no backend starts with a compatible PCM format.
     */
    void Start() {
        oboe::AudioStreamBuilder builder;
        builder.setDirection(oboe::Direction::Output)
            ->setSharingMode(oboe::SharingMode::Shared)
            ->setPerformanceMode(oboe::PerformanceMode::LowLatency)
            ->setUsage(oboe::Usage::Media)
            ->setSampleRate(kAudioSampleRate)
            ->setChannelCount(kAudioChannelCount)
            ->setFormat(oboe::AudioFormat::Float)
            ->setFormatConversionAllowed(true)
            ->setChannelConversionAllowed(true)
            ->setSampleRateConversionQuality(oboe::SampleRateConversionQuality::Medium)
            ->setDataCallback(callbacks_);
        const bool useAAudio = oboe::AudioStreamBuilder::isAAudioRecommended();
        builder.setAudioApi(useAAudio ? oboe::AudioApi::AAudio : oboe::AudioApi::OpenSLES);
        auto status = StartStream(builder);
        if (status != oboe::Result::OK && useAAudio) {
            // Devices can reject a stream after opening it, including at requestStart().
            builder.setAudioApi(oboe::AudioApi::OpenSLES);
            status = StartStream(builder);
        }
        if (status != oboe::Result::OK) {
            ReportFailure(static_cast<int>(status));
            throw std::runtime_error(
                std::string("Android audio playback failed: ") + oboe::convertToText(status));
        }
    }

    /**
     * @brief Detect when Oboe's own error handler has disconnected or closed this stream.
     * @return A playback fault or zero while the stream is healthy.
     */
    [[nodiscard]] int NativeError() const noexcept override {
        const auto fault = AudioOutput::NativeError();
        if (fault != 0 || !stream_) {
            return fault;
        }
        const auto state = stream_->getState();
        return state == oboe::StreamState::Disconnected || state == oboe::StreamState::Closed
                   ? static_cast<int>(oboe::Result::ErrorDisconnected)
                   : 0;
    }

private:

    friend struct AndroidCallbacks;

    /**
     * @brief Open, validate, and start a single backend, closing it on failure.
     * @param builder Configuration for the selected Oboe API.
     * @return Result of opening, validating, or starting the stream.
     */
    oboe::Result StartStream(oboe::AudioStreamBuilder& builder) {
        std::shared_ptr<oboe::AudioStream> stream;
        auto                               status = builder.openStream(stream);
        if (status != oboe::Result::OK) {
            return status;
        }

        const auto format = stream->getFormat();
        if (stream->getSampleRate() != kAudioSampleRate ||
            stream->getChannelCount() != static_cast<int>(kAudioChannelCount) ||
            (format != oboe::AudioFormat::Float && format != oboe::AudioFormat::I16)) {
            stream->close();
            return oboe::Result::ErrorInvalidFormat;
        }

        status = stream->requestStart();
        if (status == oboe::Result::OK) {
            stream_ = std::move(stream);
        } else {
            stream->close();
        }
        return status;
    }

    /**
     * @brief Shared callback ownership and the stream that owns its data callback lifetime.
     */
    std::shared_ptr<AndroidCallbacks>  callbacks_;
    std::shared_ptr<oboe::AudioStream> stream_;
};

/**
 * @brief Create a callback for one output instance.
 * @param output Owner that fills the Oboe PCM buffer.
 */
AndroidCallbacks::AndroidCallbacks(AndroidOutput& output) noexcept : output_(output) {
}

/**
 * @brief Convert or copy mixed PCM into Oboe's application buffer.
 * @param stream Stream describing the application PCM format.
 * @param data Destination buffer.
 * @param frames Writable frame count.
 * @return Native callback status.
 */
oboe::DataCallbackResult AndroidCallbacks::onAudioReady(
    oboe::AudioStream* stream,
    void*              data,
    std::int32_t       frames) noexcept {
    if (frames == 0) {
        return oboe::DataCallbackResult::Continue;
    }
    if (!data || frames < 0) {
        output_.ReportFailure(static_cast<int>(oboe::Result::ErrorIllegalArgument));
        return oboe::DataCallbackResult::Stop;
    }
    const auto samples = static_cast<std::size_t>(frames) * kAudioChannelCount;
    if (stream->getFormat() == oboe::AudioFormat::Float) {
        output_.Mix(std::span(static_cast<float*>(data), samples));
    } else {
        output_.Mix(std::span(static_cast<std::int16_t*>(data), samples));
    }
    output_.ReportSubmission();
    return oboe::DataCallbackResult::Continue;
}

}  // namespace

/**
 * @brief Start playback on Android's default audio route.
 * @param mixer Mixer that outlives the device.
 * @param nativeError Controller slot used by the shared mixer.
 * @return Ownership of the running device.
 */
std::unique_ptr<AudioOutput> AudioOutput::Open(AudioMixer& mixer, std::atomic<int>& nativeError) {
    auto output = std::make_unique<AndroidOutput>(mixer, nativeError);
    output->Start();
    return output;
}

}  // namespace XOS::Detail
