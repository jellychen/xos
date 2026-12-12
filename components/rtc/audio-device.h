/**
 * @file audio-device.h
 * @brief Bridges application device clocks to WebRTC's PCM transport.
 */

#ifndef XOS_RTC_AUDIO_DEVICE_H
#define XOS_RTC_AUDIO_DEVICE_H

#include "audio-block.h"
#include "result.h"

#include <modules/audio_device/include/audio_device_default.h>

#include <functional>
#include <mutex>
#include <utility>
#include <span>

namespace XOS::Rtc::Detail {

/**
 * @brief Routes 10 ms capture and playout blocks without a platform device dependency.
 */
class AudioDevice
    : public webrtc::webrtc_impl::AudioDeviceModuleDefault<webrtc::AudioDeviceModule> {
public:

    /**
     * @brief Connect this device to its owning peer's readiness notification.
     * @param changed Wake the connection waiter when registration or device state changes.
     */
    explicit AudioDevice(std::function<void()> changed) : changed_(std::move(changed)) {
    }

    /**
     * @brief Drain in-flight readiness notifications before the owning peer shuts down.
     */
    void DetachObserver() {
        std::lock_guard lock(mutex_);
        changed_ = {};
    }

    /**
     * @brief Check capture, playout and callback registration together.
     * @return True when both PCM methods can accept the first application block.
     */
    [[nodiscard]] bool IsReady() const {
        std::lock_guard lock(mutex_);
        return transport_ && recording_ && playing_;
    }

    /**
     * @brief Replace the borrowed transport while no application I/O is in flight.
     * @param transport Native audio bridge, null during shutdown.
     * @return Zero after publishing the callback.
     */
    int32_t RegisterAudioCallback(webrtc::AudioTransport* transport) override {
        std::lock_guard lock(mutex_);
        transport_ = transport;
        NotifyChanged();
        return 0;
    }

    /**
     * @brief Begin accepting application microphone blocks.
     * @return Zero after publishing recording readiness.
     */
    int32_t StartRecording() override {
        std::lock_guard lock(mutex_);
        recording_ = true;
        NotifyChanged();
        return 0;
    }

    /**
     * @brief Stop accepting microphone blocks before native sender teardown.
     * @return Zero after clearing recording readiness.
     */
    int32_t StopRecording() override {
        std::lock_guard lock(mutex_);
        recording_ = false;
        NotifyChanged();
        return 0;
    }

    /**
     * @brief Report the state requested by the voice engine.
     * @return True while the native send stream requests microphone input.
     */
    bool Recording() const override {
        std::lock_guard lock(mutex_);
        return recording_;
    }

    /**
     * @brief Hand playout timing to the application's speaker clock.
     * @return Zero after publishing playout readiness.
     */
    int32_t StartPlayout() override {
        std::lock_guard lock(mutex_);
        playing_ = true;
        NotifyChanged();
        return 0;
    }

    /**
     * @brief Stop application pulls before the native receiver is released.
     * @return Zero after clearing playout readiness.
     */
    int32_t StopPlayout() override {
        std::lock_guard lock(mutex_);
        playing_ = false;
        NotifyChanged();
        return 0;
    }

    /**
     * @brief Report the state requested by the voice engine.
     * @return True while the native receive stream requests playout.
     */
    bool Playing() const override {
        std::lock_guard lock(mutex_);
        return playing_;
    }

    /**
     * @brief Submit one captured block from the owning thread.
     * @param pcm Validated 48 kHz samples.
     * @return Success or a native transport error.
     */
    Result<void> Capture(std::span<const std::int16_t> pcm) {
        std::lock_guard lock(mutex_);
        if (!transport_ || !recording_) {
            return Result<void>::Failure(
                {ErrorCode::NOT_READY, "Microphone transport is not ready"});
        }
        uint32_t level = 0;
        if (transport_->RecordedDataIsAvailable(
                pcm.data(), pcm.size(), 2, 1, kAudioSampleRate, 0, 0, 0, false, level)) {
            return Result<void>::Failure({ErrorCode::BACKEND, "Submitting microphone PCM failed"});
        }
        return Result<void>::Success();
    }

    /**
     * @brief Read one mixed audio block into application storage.
     * @param pcm Output space for ten milliseconds.
     * @return Success when the complete block was rendered.
     */
    Result<void> Render(std::span<std::int16_t> pcm) {
        std::lock_guard lock(mutex_);
        if (!transport_ || !playing_) {
            return Result<void>::Failure({ErrorCode::NOT_READY, "Speaker transport is not ready"});
        }
        size_t  count   = 0;
        int64_t elapsed = 0, ntp = 0;
        if (transport_->NeedMorePlayData(
                pcm.size(), 2, 1, kAudioSampleRate, pcm.data(), count, &elapsed, &ntp) ||
            count != pcm.size()) {
            return Result<void>::Failure({ErrorCode::BACKEND, "Reading speaker PCM failed"});
        }
        return Result<void>::Success();
    }

private:

    /**
     * @brief Notify the peer while its observer remains registered.
     * @pre The caller holds mutex_ across the notification.
     */
    void NotifyChanged() const {
        if (changed_) {
            changed_();
        }
    }

    /**
     * @brief Serializes registration and use of the borrowed audio transport.
     */
    mutable std::mutex mutex_;
    /**
     * @brief Signals the owning peer without calling any native audio method.
     */
    std::function<void()> changed_;
    /**
     * @brief Capture and playout state requested by the native voice engine.
     */
    bool recording_ = false;
    bool playing_   = false;
    /**
     * @brief Owned by WebRTC until unregistered.
     */
    webrtc::AudioTransport* transport_ = nullptr;
};

}

#endif
