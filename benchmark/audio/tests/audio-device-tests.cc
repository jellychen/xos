/**
 * @file audio-device-tests.cc
 * @brief Exercises device faults, stalls and recovery without using host audio hardware.
 */

#include "../../../components/av/audio/audio-mixer.h"
#include "../../../components/av/audio/audio-device-control.h"
#include "../../../components/av/audio/platform/audio-output.h"

#include <array>
#include <atomic>
#include <chrono>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {

using XOS::AudioDeviceStatus;
using XOS::AudioMixer;
using XOS::Detail::AudioDeviceControl;
using XOS::Detail::AudioDeviceRecoveryPolicy;
using XOS::Detail::AudioOutput;
using namespace std::chrono_literals;

/**
 * @brief Shared signals and counters for controlled backend failures.
 */
struct DeviceFixture {
    /**
     * @brief Faults at startup or during rendering, stall toggle, and open failure toggle.
     */
    std::atomic<int>  startup_fault_{};
    std::atomic<int>  fault_{};
    std::atomic<bool> stalled_{};
    std::atomic<bool> refuse_open_{};

    /**
     * @brief Number of factory calls and destroyed output objects.
     */
    std::atomic<unsigned> opens_{};
    std::atomic<unsigned> closes_{};
};

/**
 * @brief Emulates a platform backend that renders, stops submitting, or signals a fault.
 */
class TestOutput final : public AudioOutput {
public:

    /**
     * @brief Start emulated device submissions on a distinct thread.
     * @param mixer Mixer receiving output requests.
     * @param error Native fault slot for the controller.
     * @param fixture Shared fault controls that outlive the output.
     */
    TestOutput(AudioMixer& mixer, std::atomic<int>& error, DeviceFixture& fixture)
        : AudioOutput(mixer, error),
          fixture_(fixture),
          startup_fault_(fixture.startup_fault_.exchange(0)),
          worker_([this] { Run(); }) {
    }

    /**
     * @brief Wait for the emulated callback thread before reporting device closure.
     */
    ~TestOutput() override {
        stopping_.store(true, std::memory_order_relaxed);
        worker_.join();
        fixture_.closes_.fetch_add(1);
    }

    /**
     * @brief Read a startup fault exposed through the backend's own state.
     * @return Native error code or zero while running.
     */
    [[nodiscard]] int NativeError() const noexcept override {
        return startup_fault_ != 0 ? startup_fault_ : AudioOutput::NativeError();
    }

private:

    /**
     * @brief Submit fixed audio blocks or report the fixture's requested fault.
     */
    void Run() noexcept {
        if (startup_fault_ != 0) {
            return;
        }
        std::array<float, 128> block;
        while (!stopping_.load(std::memory_order_relaxed)) {
            const auto fault = fixture_.fault_.exchange(0);
            if (fault != 0) {
                ReportFailure(fault);
                return;
            }
            // Continue producing PCM while the emulated driver stops accepting it.
            Mix(block);
            if (!fixture_.stalled_.load()) {
                ReportSubmission();
            }
            std::this_thread::sleep_for(1ms);
        }
    }

    /**
     * @brief Shared controls, initial device error, and callback thread resources.
     */
    DeviceFixture&    fixture_;
    const int         startup_fault_;
    std::atomic<bool> stopping_{false};
    std::thread       worker_;
};

/**
 * @brief Fail a verification with its behavioral expectation.
 * @param condition Whether the expectation held.
 * @param message Failure detail for the test runner.
 */
void Expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Make a backend factory that can fail opens during recovery.
 * @param fixture Shared controls retained by the test.
 * @return Callable for the controller's worker.
 */
AudioDeviceControl::OpenOutput MakeFactory(DeviceFixture& fixture) {
    return [&fixture](AudioMixer& mixer, std::atomic<int>& error) -> std::unique_ptr<AudioOutput> {
        fixture.opens_.fetch_add(1);
        if (fixture.refuse_open_.load()) {
            throw std::runtime_error("Fixture is refusing audio devices");
        }
        return std::make_unique<TestOutput>(mixer, error, fixture);
    };
}

/**
 * @brief Build a short policy with time for the host to observe and cancel backoff.
 * @return Fixture recovery timing.
 */
AudioDeviceRecoveryPolicy TestPolicy() {
    return {5ms, 70ms, 60ms, 200ms, 3};
}

/**
 * @brief Wait until the given state and recovery count are both published.
 * @param controller Device controller under test.
 * @param state Expected lifecycle state.
 * @param recoveries Minimum number of successful automatic opens.
 * @return Matching snapshot or a failure after the test deadline.
 */
AudioDeviceStatus WaitFor(
    const AudioDeviceControl& controller,
    AudioDeviceStatus::State  state,
    unsigned                  recoveries = 0) {
    const auto end = std::chrono::steady_clock::now() + 3s;
    while (std::chrono::steady_clock::now() < end) {
        const auto status = controller.Status();
        if (status.state_ == state && status.recoveries_ >= recoveries) {
            return status;
        }
        std::this_thread::sleep_for(1ms);
    }
    throw std::runtime_error("Device did not reach the expected state");
}

/**
 * @brief Reject a disconnected output before acknowledging start and allow a fresh start.
 */
void TestStartupFault() {
    AudioMixer         mixer;
    DeviceFixture      fixture;
    AudioDeviceControl controller(mixer, MakeFactory(fixture), TestPolicy());
    fixture.startup_fault_.store(-81);
    bool failed = false;
    try {
        controller.Post(true).get();
    } catch (const std::runtime_error&) {
        failed = true;
    }
    Expect(failed, "Start acknowledged a disconnected audio output");
    const auto status = controller.Status();
    Expect(
        status.state_ == AudioDeviceStatus::State::FAILED &&
            status.fault_ == AudioDeviceStatus::Fault::OPEN_FAILED && status.native_error_ == -81 &&
            fixture.closes_.load() == 1,
        "A startup fault lost the native error or leaked the failed output");

    controller.Post(true).get();
    Expect(
        controller.Status().state_ == AudioDeviceStatus::State::RUNNING &&
            fixture.opens_.load() == 2,
        "A startup failure prevented starting a fresh output");
    controller.Post(false).get();
}

/**
 * @brief Verify reported failure and stall recovery, including continued voice progress.
 */
void TestRecovery() {
    AudioMixer         mixer(2);
    DeviceFixture      fixture;
    AudioDeviceControl controller(mixer, MakeFactory(fixture), TestPolicy());
    const auto         voice = mixer.Play(
        XOS::AudioBuffer::FromInterleaved(std::vector<float>(480000, 0.0f)), {.loop_ = true});
    controller.Post(true).get();
    fixture.startup_fault_.store(-84);
    fixture.fault_.store(-83);
    const auto recovering = WaitFor(controller, AudioDeviceStatus::State::RECOVERING);
    Expect(recovering.native_error_ == -83, "Recovery lost the native driver error");
    const auto before    = mixer.Position(voice).value();
    const auto recovered = WaitFor(controller, AudioDeviceStatus::State::RUNNING, 1);
    Expect(
        recovered.reopen_attempts_ == 2 && recovered.recoveries_ == 1 &&
            recovered.native_error_ == -84 && fixture.closes_.load() == 2,
        "Recovery accepted a replacement with a startup fault or lost its native error");
    const auto deadline = std::chrono::steady_clock::now() + 1s;
    while (mixer.Position(voice).value() == before && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(1ms);
    }
    Expect(mixer.Position(voice).value() > before, "Recovery reset or failed to resume playback");

    fixture.stalled_.store(true);
    const auto stalled = WaitFor(controller, AudioDeviceStatus::State::RECOVERING, 1);
    Expect(
        stalled.fault_ == AudioDeviceStatus::Fault::STALLED,
        "The controller missed a device that stopped accepting samples");
    fixture.stalled_.store(false);
    const auto reconnected = WaitFor(controller, AudioDeviceStatus::State::RUNNING, 2);
    Expect(reconnected.reopen_attempts_ == 3, "Stalled output did not use the next retry");
    controller.Post(false).get();
}

/**
 * @brief Repeated start must preserve a device that has rendered since the last health poll.
 */
void TestStartWithFreshCallbacks() {
    AudioMixer    mixer;
    DeviceFixture fixture;
    auto          policy  = TestPolicy();
    policy.poll_interval_ = 2s;
    policy.stall_timeout_ = 25ms;
    AudioDeviceControl controller(mixer, MakeFactory(fixture), policy);
    controller.Post(true).get();
    const auto observed = mixer.Stats().device_blocks_;
    std::this_thread::sleep_for(50ms);
    Expect(mixer.Stats().device_blocks_ > observed, "Fixture did not submit fresh audio");

    controller.Post(true).get();
    Expect(
        fixture.opens_.load() == 1 && fixture.closes_.load() == 0,
        "Repeated start reopened a device that was still supplying PCM");
    controller.Post(false).get();
}

/**
 * @brief Verify the retry limit and manual restart after the driver becomes available.
 */
void TestRetryLimit() {
    AudioMixer         mixer;
    DeviceFixture      fixture;
    const auto         policy = TestPolicy();
    AudioDeviceControl controller(mixer, MakeFactory(fixture), policy);
    controller.Post(true).get();
    fixture.refuse_open_.store(true);
    fixture.fault_.store(-8);

    const auto failed = WaitFor(controller, AudioDeviceStatus::State::FAILED);
    Expect(
        failed.reopen_attempts_ == policy.max_attempts_ && fixture.opens_.load() == 4,
        "Device recovery did not stop at its configured retry limit");
    Expect(
        failed.fault_ == AudioDeviceStatus::Fault::OPEN_FAILED && failed.native_error_ == -8,
        "A reopen failure discarded the original fault code");
    std::this_thread::sleep_for(80ms);
    Expect(fixture.opens_.load() == 4, "A terminally failed device kept reopening");

    fixture.refuse_open_.store(false);
    controller.Post(true).get();
    const auto running = WaitFor(controller, AudioDeviceStatus::State::RUNNING);
    Expect(
        running.reopen_attempts_ == 0 && running.native_error_ == 0,
        "An explicit start did not clear the recovery episode");
}

/**
 * @brief Verify that Stop during backoff cancels any queued automatic device restart.
 */
void TestStopDuringBackoff() {
    AudioMixer    mixer;
    DeviceFixture fixture;
    auto          policy = TestPolicy();
    policy.retry_delay_  = 200ms;
    AudioDeviceControl controller(mixer, MakeFactory(fixture), policy);
    controller.Post(true).get();
    fixture.fault_.store(-9);
    static_cast<void>(WaitFor(controller, AudioDeviceStatus::State::RECOVERING));
    controller.Post(false).get();
    std::this_thread::sleep_for(230ms);
    Expect(
        controller.Status().state_ == AudioDeviceStatus::State::CLOSED &&
            fixture.opens_.load() == 1 && fixture.closes_.load() == 1,
        "A stopped controller attempted to reopen the device");
}

}  // namespace

/**
 * @brief Run deterministic fault-injection checks.
 * @return Zero when all device recovery checks pass.
 */
int main() {
    try {
        TestStartupFault();
        TestRecovery();
        TestStartWithFreshCallbacks();
        TestRetryLimit();
        TestStopDuringBackoff();
        std::cout << "Audio device recovery tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
