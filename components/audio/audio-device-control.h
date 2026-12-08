/**
 * @file audio-device-control.h
 * @brief Serializes potentially blocking native device operations on a control thread.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_DEVICE_CONTROL_H
#define NXR_COMPONENTS_AUDIO_AUDIO_DEVICE_CONTROL_H

#include "audio-device-recovery-policy.h"
#include "audio-device-status.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <future>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

namespace XOS {

class AudioMixer;

namespace Detail {

class AudioOutput;

/**
 * @brief Owns native device operations separately from the mixer and decoding workers.
 */
class AudioDeviceControl final {
public:

    /**
     * @brief Opens a platform output bound to this controller's callback fault slot.
     */
    using OpenOutput = std::function<std::unique_ptr<AudioOutput>(AudioMixer&, std::atomic<int>&)>;

    /**
     * @brief Start a command worker for one audio context.
     * @param mixer Mixer kept alive through worker teardown.
     */
    explicit AudioDeviceControl(AudioMixer& mixer);

    /**
     * @brief Start the controller with a supplied output factory and recovery policy.
     * @param mixer Mixer kept alive through worker teardown.
     * @param openOutput Factory invoked only on the device control worker.
     * @param policy Timings and retry limit for observing and reopening output.
     */
    AudioDeviceControl(AudioMixer& mixer, OpenOutput openOutput, AudioDeviceRecoveryPolicy policy);

    /**
     * @brief Cancel pending commands and close the device on its control worker.
     */
    ~AudioDeviceControl();

    /**
     * @brief Queue an ordered native device operation.
     * @param open True to open or recover the device, false to close it.
     * @return Future completed after the command or with its error.
     * @throws std::runtime_error If the command queue is full.
     */
    [[nodiscard]] std::future<void> Post(bool open);

    /**
     * @brief Inspect the latest output state without calling the platform.
     * @return Snapshot of the state and first reported native runtime error.
     */
    [[nodiscard]] AudioDeviceStatus Status() const noexcept;

private:

    /**
     * @brief Monotonic time used for device health and retry scheduling.
     */
    using Clock = std::chrono::steady_clock;

    /**
     * @brief Consume commands until destruction and close the output before returning.
     */
    void Run();

    /**
     * @brief Apply a start or stop command on the native device owner thread.
     * @param open True to start, false to stop.
     */
    void Apply(bool open);

    /**
     * @brief Observe output health or make a due automatic reopen attempt.
     */
    void Poll();

    /**
     * @brief Open the output and initialize its heartbeat.
     */
    void OpenDevice();

    /**
     * @brief Record the current fault and schedule the next eligible reopen.
     */
    void ScheduleReopen();

    /**
     * @brief Publish the worker's status snapshot to the host.
     */
    void PublishStatus();

    /**
     * @brief Mixer and native handle, accessed by the device command worker.
     */
    AudioMixer&                  mixer_;
    OpenOutput                   open_output_;
    AudioDeviceRecoveryPolicy    policy_;
    std::unique_ptr<AudioOutput> output_;

    /**
     * @brief Device-worker status and native fault slot written by the active backend.
     */
    AudioDeviceStatus status_;
    std::atomic<int>  native_error_{};

    /**
     * @brief Worker-only heartbeat counters, recovery budget and optional retry deadline.
     */
    unsigned                         last_submitted_{};
    Clock::time_point                last_activity_;
    std::optional<Clock::time_point> healthy_since_;
    unsigned                         consecutive_attempts_{};
    std::optional<Clock::time_point> retry_at_;

    /**
     * @brief Synchronizes the command queue, published status and shutdown flag.
     */
    mutable std::mutex                     mutex_;
    AudioDeviceStatus                      published_status_;
    std::condition_variable                ready_;
    std::deque<std::packaged_task<void()>> commands_;
    bool                                   closing_{false};

    /**
     * @brief Owner of native start, stop, and close operations.
     */
    std::thread worker_;
};

}  // namespace Detail
}  // namespace XOS

#endif
