/**
 * @file audio-device-control.cc
 * @brief Runs native output management outside the application and render threads.
 */

#include "audio-device-control.h"
#include "platform/audio-output.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace XOS::Detail {
namespace {

using State = AudioDeviceStatus::State;
using Fault = AudioDeviceStatus::Fault;

}  // namespace

/**
 * @brief Launch the worker using the native output factory and standard retry timings.
 * @param mixer Mixer borrowed for the worker lifetime.
 */
AudioDeviceControl::AudioDeviceControl(AudioMixer& mixer)
    : AudioDeviceControl(mixer, AudioOutput::Open, {}) {
}

/**
 * @brief Launch a worker with the supplied factory and timing policy.
 * @param mixer Mixer borrowed for the worker lifetime.
 * @param openOutput Factory invoked on the device worker.
 * @param policy Timings and retry limit for native output.
 */
AudioDeviceControl::AudioDeviceControl(
    AudioMixer&               mixer,
    OpenOutput                openOutput,
    AudioDeviceRecoveryPolicy policy)
    : mixer_(mixer),
      open_output_(std::move(openOutput)),
      policy_(policy),
      worker_([this] { Run(); }) {
}

/**
 * @brief Wake and join the worker so native callbacks stop before mixer destruction.
 */
AudioDeviceControl::~AudioDeviceControl() {
    {
        const std::lock_guard lock(mutex_);
        closing_ = true;
    }
    ready_.notify_one();
    worker_.join();
}

/**
 * @brief Submit a FIFO command with independently owned future state.
 * @param open Whether to open the native output.
 * @return Future completed by this device worker.
 */
std::future<void> AudioDeviceControl::Post(bool open) {
    // Bound queued transitions if a host submits commands faster than its device can respond.
    constexpr std::size_t      kMaxCommands = 32;
    std::packaged_task<void()> command([this, open] { Apply(open); });
    auto                       result = command.get_future();
    {
        const std::lock_guard lock(mutex_);
        if (commands_.size() == kMaxCommands) {
            throw std::runtime_error("Audio device command queue is full");
        }
        commands_.push_back(std::move(command));
    }
    ready_.notify_one();
    return result;
}

/**
 * @brief Read the status snapshot without calling into an audio driver.
 * @return Latest published lifecycle and recovery state.
 */
AudioDeviceStatus AudioDeviceControl::Status() const noexcept {
    const std::lock_guard lock(mutex_);
    return published_status_;
}

/**
 * @brief Process device commands and run due recovery work outside the posting lock.
 */
void AudioDeviceControl::Run() {
    auto nextPoll = Clock::now() + policy_.poll_interval_;
    for (;;) {
        std::packaged_task<void()> command;
        {
            std::unique_lock lock(mutex_);
            const auto       ready = [this] { return closing_ || !commands_.empty(); };
            // A closed or terminally failed device has no health work and needs no polling.
            if (output_ || retry_at_) {
                const auto wake = retry_at_ ? std::min(nextPoll, *retry_at_) : nextPoll;
                ready_.wait_until(lock, wake, ready);
            } else {
                ready_.wait(lock, ready);
            }
            if (closing_) {
                break;
            }
            if (!commands_.empty()) {
                command = std::move(commands_.front());
                commands_.pop_front();
            }
        }
        const bool hasCommand = command.valid();
        if (hasCommand) {
            command();
        }
        // Observe an active device even when hosts continuously post start commands.
        // Automatic reopens wait for explicit queued operations, which may include a stop.
        if (!hasCommand || (output_ && Clock::now() >= nextPoll)) {
            Poll();
            nextPoll = Clock::now() + policy_.poll_interval_;
        }
    }

    // Native teardown runs on the same worker that opened the output.
    output_.reset();
}

/**
 * @brief Apply an explicit device command without changing the mixer's voice state.
 * @param open True to start or restart, false to close and cancel recovery.
 */
void AudioDeviceControl::Apply(bool open) {
    if (open && output_ && output_->NativeError() == 0 &&
        (Clock::now() - last_activity_ < policy_.stall_timeout_ ||
         output_->SubmittedBlocks() != last_submitted_)) {
        return;
    }

    output_.reset();
    retry_at_.reset();
    consecutive_attempts_ = 0;
    status_               = {};
    if (!open) {
        PublishStatus();
        return;
    }

    status_.state_ = State::STARTING;
    PublishStatus();
    try {
        OpenDevice();
        PublishStatus();
    } catch (...) {
        status_.state_        = State::FAILED;
        status_.fault_        = Fault::OPEN_FAILED;
        status_.native_error_ = native_error_.load(std::memory_order_relaxed);
        PublishStatus();
        throw;
    }
}

/**
 * @brief Detect a native fault or missing callbacks and attempt scheduled recovery.
 */
void AudioDeviceControl::Poll() {
    const auto now = Clock::now();
    if (output_) {
        const auto code      = output_->NativeError();
        const auto submitted = output_->SubmittedBlocks();
        const bool stalled   = now - last_activity_ >= policy_.stall_timeout_;
        if (code != 0 || (stalled && submitted == last_submitted_)) {
            status_.fault_        = code != 0 ? Fault::NATIVE : Fault::STALLED;
            status_.native_error_ = code;
            ScheduleReopen();
            return;
        }
        if (submitted != last_submitted_) {
            last_submitted_ = submitted;
            last_activity_  = now;
            // A long observation gap cannot be counted as a continuous healthy interval.
            if (!healthy_since_ || stalled) {
                healthy_since_ = now;
            }
            if (now - *healthy_since_ >= policy_.healthy_interval_) {
                consecutive_attempts_ = 0;
            }
        }
        return;
    }

    if (!retry_at_ || now < *retry_at_) {
        return;
    }
    retry_at_.reset();
    ++consecutive_attempts_;
    ++status_.reopen_attempts_;
    PublishStatus();
    try {
        OpenDevice();
        ++status_.recoveries_;
        PublishStatus();
    } catch (...) {
        status_.fault_  = Fault::OPEN_FAILED;
        const auto code = native_error_.load(std::memory_order_relaxed);
        if (code != 0) {
            status_.native_error_ = code;
        }
        ScheduleReopen();
    }
}

/**
 * @brief Open the platform output and begin watching the new device's submissions.
 */
void AudioDeviceControl::OpenDevice() {
    native_error_.store(0, std::memory_order_relaxed);
    auto output = open_output_(mixer_, native_error_);
    if (!output) {
        throw std::runtime_error("Audio output factory returned no device");
    }
    if (const auto error = output->NativeError(); error != 0) {
        int expected = 0;
        native_error_.compare_exchange_strong(expected, error, std::memory_order_relaxed);
        throw std::runtime_error("Audio output reported a fault during startup");
    }
    output_         = std::move(output);
    last_submitted_ = output_->SubmittedBlocks();
    last_activity_  = Clock::now();
    healthy_since_.reset();
    status_.state_ = State::RUNNING;
}

/**
 * @brief Stop the faulted backend and use a bounded delay before reopening the default route.
 */
void AudioDeviceControl::ScheduleReopen() {
    status_.state_ =
        consecutive_attempts_ < policy_.max_attempts_ ? State::RECOVERING : State::FAILED;
    PublishStatus();
    output_.reset();

    if (status_.state_ == State::RECOVERING) {
        // Limit the factor even if the test policy supplies a larger retry budget.
        const auto factor = 1U << std::min(consecutive_attempts_, 3U);
        retry_at_         = Clock::now() + policy_.retry_delay_ * factor;
    }
}

/**
 * @brief Copy the device-worker snapshot while synchronizing with the host.
 */
void AudioDeviceControl::PublishStatus() {
    const std::lock_guard lock(mutex_);
    published_status_ = status_;
}

}  // namespace XOS::Detail
