/**
 * @file platform-status-recovery-tests.cc
 * @brief Exercises native status recovery with an in-process provider.
 */

#include "../../components/platform/backend/apple-notification-queue.h"
#include "../../components/platform/backend/backend-internal.h"
#include "../../components/platform/backend/schedule-internal.h"
#include "../../components/platform/backend/status-internal.h"
#include "../../components/platform/backend/system-event-worker.h"
#include "platform-status-accuracy.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <future>
#include <iostream>
#include <new>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <utility>

namespace {

using namespace XOS::Platform;
using namespace XOS::Platform::Internal;

// The test controls when the native observer can attach and counts its independent work.
std::atomic<bool>     nativeAvailable{false};
std::atomic<unsigned> snapshotReads{0};
std::atomic<unsigned> attachAttempts{0};
std::promise<void>    firstRetry;

// The recovery tests inject transient read failures and extreme wall-clock adjustments.
unsigned              failedPowerReads  = 0;
bool                  exhaustPowerReads = false;
std::atomic<bool>     clockAtMaximum{false};
std::atomic<unsigned> clockReads{0};
bool                  powerUnsupported = false;

// The drain test controls when the native registration may finish its teardown.
bool                     waitDuringUnregister = false;
std::promise<void>       unregisterStarted, unregisterAllowed;
const std::shared_future allowUnregister = unregisterAllowed.get_future().share();

// These cases cover cancellation in native setup and a recovered source with partial coverage.
bool               waitDuringRegistration = false;
bool               useSampledRegistration = false;
std::promise<void> registrationStarted, registrationAllowed;

// This test retains old platform callbacks to reproduce queued notifications after reattachment.
bool                       testRetiredCallbacks = false;
std::promise<SignalStatus> firstRegistration, replacementRegistration;
std::atomic<int>           batteryLevel{75};

// Peripheral snapshots change only when the test advances their phase.
std::atomic<int>  peripheralPhase{0};
std::atomic<bool> usbBaselineRead{false};
std::string       clipboardText;

// The network provider independently varies record order and local address assignments.
std::atomic<int> networkPhase{0};
// The accuracy test installs independent controlled readers for every topic.
bool useAccuracyFixture = false;
// Scheduling providers can fail before they take ownership of a completion.
bool rejectScheduling = false;

/**
 * @brief Supplies the portable Backend entry point without a system-specific factory.
 */
struct TestBackend final : Backend {
    /**
     * @brief Creates a backend using the test adapter below.
     */
    TestBackend() = default;
};

/**
 * @brief Counts snapshot reads and returns the current test battery level.
 * @return Controlled power snapshot.
 */
Result<PowerStatus> ReadPower() {
    if (powerUnsupported) {
        ++snapshotReads;
        return Unsupported();
    }
    if (++snapshotReads <= failedPowerReads) {
        if (exhaustPowerReads) {
            throw std::bad_alloc();
        }
        throw std::runtime_error("Test power service did not complete its read");
    }
    PowerStatus power;
    power.battery_percent_ = batteryLevel.load();
    return power;
}

/**
 * @brief Models a reader installed on a target whose runtime lacks the capability.
 * @param topic Topic to inspect without reading its status.
 * @return False when the test disables power support on the current system.
 */
bool SupportsTestStatus(StatusTopic topic) {
    return topic != StatusTopic::POWER || !powerUnsupported;
}

/**
 * @brief Simulates a jump between the endpoints of the native wall-clock duration.
 * @param clock Platform snapshot to update.
 */
void ReadExtremeClock(ClockStatus& clock) {
    using Time = std::chrono::system_clock::time_point;
    ++clockReads;
    clock.utc_ = clockAtMaximum ? Time::max() : Time::min();
}

/**
 * @brief Reports whether the provider can attach an observer at this time.
 * @return The current advertised source.
 */
ObservationSource ExpectedSource(StatusTopic) {
    return nativeAvailable ? ObservationSource::NATIVE : ObservationSource::SAMPLED;
}

/**
 * @brief Attempts registration against the test's current service state.
 * @param topic Topic that the successful observer reports.
 * @param signal Callback that wakes the subscription.
 * @return Active native registration or an empty token while unavailable.
 */
NativeObservation ObservePower(StatusTopic topic, SignalStatus signal) {
    if (waitDuringRegistration) {
        if (++attachAttempts == 2) {
            registrationStarted.set_value();
            registrationAllowed.get_future().wait();
        }
        return {ObservationSource::NATIVE, ListenForStatusSignals(topic, std::move(signal))};
    }
    if (waitDuringUnregister) {
        return {ObservationSource::NATIVE, std::shared_ptr<int>(new int, [](int* lease) {
                    unregisterStarted.set_value();
                    allowUnregister.wait();
                    delete lease;
                })};
    }
    if (testRetiredCallbacks) {
        const auto attempt = ++attachAttempts;
        if (attempt == 1) {
            firstRegistration.set_value(signal);
        } else if (attempt == 2) {
            replacementRegistration.set_value(signal);
        }
        return {ObservationSource::NATIVE, std::make_shared<int>(attempt)};
    }
    const bool available = nativeAvailable.load();
    if (++attachAttempts == 2) {
        // Capture this attempt's outcome before the test restores the provider.
        firstRetry.set_value();
    }
    if (!available) {
        return {};
    }
    const auto source =
        useSampledRegistration ? ObservationSource::SAMPLED : ObservationSource::NATIVE;
    return {source, ListenForStatusSignals(topic, std::move(signal))};
}

/**
 * @brief Simulates native clipboard revisions independently of the returned text.
 * @return Revision matching the current test phase.
 */
Result<ClipboardStatus> ReadClipboardRevision() {
    return ClipboardStatus{static_cast<std::uint64_t>(peripheralPhase.load())};
}

/**
 * @brief Supplies an explicitly requested clipboard value for the test.
 * @return A UTF-8 copy of the stored text.
 */
Result<std::optional<std::string>> ReadClipboardText() {
    return std::optional<std::string>(clipboardText);
}

/**
 * @brief Records validated simulated clipboard contents.
 * @param text Text supplied by the portable API.
 * @return Success after the fake provider accepts the supplied bytes.
 */
ActionResult WriteClipboardText(std::string_view text) {
    clipboardText = text;
    return std::monostate{};
}

/**
 * @brief Simulates initial USB devices, read failure, and successful reconnection.
 * @return USB inventory or a transient error for the current phase.
 */
Result<UsbStatus> ReadUsb() {
    const int phase = peripheralPhase.load();
    if (phase == 0) {
        usbBaselineRead.store(true);
        return UsbStatus{{{.id_ = "first"}}};
    }
    if (phase == 1) {
        return Unavailable("USB inventory temporarily unavailable");
    }
    return UsbStatus{{{.id_ = "second"}}};
}

/**
 * @brief Changes output volume independently from the simulated headphone state.
 * @return Volume snapshot corresponding to the test phase.
 */
Result<AudioStatus> ReadAudio() {
    return AudioStatus{.volume_percent_ = peripheralPhase == 0 ? 28 : 57};
}

/**
 * @brief Simulates an attached microphone and a switched headphone connection.
 * @return Current simulated endpoint inventory.
 */
Result<AudioDevicesStatus> ReadAudioDevices() {
    return AudioDevicesStatus{
        {{.id_        = "mic",
          .kind_      = AudioDeviceKind::MICROPHONE,
          .connected_ = true,
          .built_in_  = true},
         {.id_ = "headphones", .connected_ = peripheralPhase != 0, .active_ = false},
         {.id_ = "speaker", .kind_ = AudioDeviceKind::SPEAKER, .connected_ = true}}
    };
}

/**
 * @brief Simulates multiple capture endpoints that share a device identity.
 * @return Empty inventory before the device is attached, followed by its duplicated identity.
 */
Result<CameraStatus> ReadCameras() {
    return peripheralPhase == 0 ? CameraStatus{} : CameraStatus{{"camera", "camera"}};
}

/**
 * @brief Simulates hardware with an optional attached keyboard and limited role coverage.
 * @return Input inventory before or after the keyboard connects.
 */
Result<InputDevicesStatus> ReadInputDevices() {
    InputDevicesStatus status{.supported_kinds_ = {InputDeviceKind::KEYBOARD}};
    if (peripheralPhase != 0) {
        status.devices_.push_back({"keyboard", "External Keyboard", InputDeviceKind::KEYBOARD});
    }
    return status;
}

/**
 * @brief Supplies differently ordered records, then changes one assigned IPv4 address.
 * @return Simulated inventory with a scoped IPv6 address and an inaccessible MAC address.
 */
Result<NetworkInterfacesStatus> ReadNetworkInterfaces() {
    const auto       phase = networkPhase.load();
    const IpAddress  ipv4{IpAddressFamily::IPV4, phase == 2 ? "192.0.2.2" : "192.0.2.1", 24};
    const IpAddress  ipv6{IpAddressFamily::IPV6, "fe80::1", 64, 7};
    NetworkInterface network{
        .id_ = "ethernet", .name_ = "Ethernet", .index_ = 7, .up_ = true, .loopback_ = false};
    NetworkInterface loopback{.id_ = "loopback", .name_ = "Loopback", .loopback_ = true};
    if (phase == 0) {
        network.addresses_ = {ipv6, ipv4, ipv4};
        return NetworkInterfacesStatus{
            {std::move(loopback), std::move(network)}
        };
    }
    network.addresses_ = {ipv4, ipv6};
    return NetworkInterfacesStatus{
        {std::move(network), std::move(loopback)}
    };
}

/**
 * @brief Fails the test if a required observation is missing.
 * @param condition Required condition.
 * @param message Failure diagnostic.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Checks unsupported observations and native filesystem error translation.
 */
void CheckUnsupportedStatus() {
    powerUnsupported = true;
    const TestBackend backend;
    /*
     * Read and subscription capability checks must leave optional clock metadata untouched.
     * A subsequent snapshot still obtains it from the provider.
     */
    Require(
        backend.Query(StatusTopic::CLOCK, StatusOperation::READ).availability_ ==
                Availability::AVAILABLE &&
            backend.Query(StatusTopic::CLOCK, StatusOperation::SUBSCRIBE).availability_ ==
                Availability::AVAILABLE &&
            clockReads == 0,
        "A clock capability check read native metadata");
    (void)backend.GetClockStatus();
    Require(clockReads == 1, "The clock snapshot skipped its native metadata provider");
    const auto read  = backend.Query(StatusTopic::POWER, StatusOperation::READ);
    const auto watch = backend.Query(StatusTopic::POWER, StatusOperation::SUBSCRIBE);
    Require(
        read.availability_ == Availability::UNSUPPORTED &&
            watch.availability_ == Availability::UNSUPPORTED && !watch.observation_,
        "Queries must agree that the runtime lacks power support");

    const auto  subscription = backend.Subscribe(StatusTopic::POWER, [](const StatusEvent&) {});
    const auto* error        = std::get_if<Error>(&subscription);
    Require(
        error && error->code_ == ErrorCode::UNSUPPORTED,
        "An unsupported subscription was accepted");
    Require(
        attachAttempts == 0 && snapshotReads == 0,
        "An unsupported subscription touched the provider");
    const auto power = backend.GetPowerStatus();
    Require(
        std::get<Error>(power).code_ == ErrorCode::UNSUPPORTED,
        "The direct reader disagreed with the probe");

    const auto bluetooth = backend.SubscribeBluetoothStatus([](const StatusEvent&) {});
    Require(
        backend.HasBluetooth() == Result<bool>(Unsupported()) &&
            backend.IsBluetoothEnabled() == Result<bool>(Unsupported()) &&
            backend.SetBluetoothEnabled(true) == ActionResult(Unsupported()) &&
            backend.SetBluetoothEnabled(false) == ActionResult(Unsupported()) &&
            std::holds_alternative<Error>(bluetooth) &&
            std::get<Error>(bluetooth).code_ == ErrorCode::UNSUPPORTED,
        "A backend without Bluetooth must report unsupported for every operation");

    // Some systems distinguish an absent API from an unsupported operation on a volume.
    for (const auto code :
         {std::errc::function_not_supported,
          std::errc::not_supported,
          std::errc::operation_not_supported}) {
        const auto fileError = FileError(std::make_error_code(code));
        Require(
            fileError.code_ == ErrorCode::UNSUPPORTED,
            "An unsupported filesystem mapped to a system failure");
    }
    Require(
        FileError(std::make_error_code(std::errc::read_only_file_system)).code_ ==
                ErrorCode::PERMISSION_DENIED &&
            FileError(std::make_error_code(std::errc::file_exists)).code_ == ErrorCode::CONFLICT &&
            FileError(std::make_error_code(std::errc::no_such_process)).code_ ==
                ErrorCode::UNAVAILABLE,
        "The portable file and process error mapping lost a native cause");
}

/**
 * @brief Tests native snapshot recovery after a platform exception without any further signal.
 * @param exhaust Whether the provider exhausts memory instead of reporting a service exception.
 */
void CheckReadRecovery(bool exhaust = false) {
    using namespace std::chrono_literals;
    failedPowerReads  = 2;
    exhaustPowerReads = exhaust;
    nativeAvailable   = true;
    const TestBackend         backend;
    std::promise<StatusEvent> failed, recovered;
    auto                      first        = failed.get_future();
    auto                      second       = recovered.get_future();
    auto                      subscription = std::get<StatusSubscription>(backend.Subscribe(
        StatusTopic::POWER,
        [&](const StatusEvent& event) {
            if (event.reason_ == StatusEventReason::INITIAL) {
                failed.set_value(event);
            } else if (std::holds_alternative<StatusValue>(event.current_)) {
                recovered.set_value(event);
            }
        },
        {.interval_ = std::chrono::milliseconds::max()}));

    Require(first.wait_for(3s) == std::future_status::ready, "Missing failed read event");
    const auto failure = first.get();
    Require(
        std::get<Error>(failure.current_).code_ ==
            (exhaust ? ErrorCode::RESOURCE_EXHAUSTED : ErrorCode::SYSTEM_ERROR),
        "Expected the portable error matching the provider exception");
    Require(second.wait_for(7s) == std::future_status::ready, "The read did not recover");
    const auto success = second.get();
    Require(subscription.CancelAndWait(3s), "The recovered registration did not close");
    Require(
        success.source_ == ObservationSource::NATIVE && success.sequence_ == 2 &&
            attachAttempts == 1 && snapshotReads == 3,
        "Recovery must retain the original observer and coalesce repeated errors");
}

/**
 * @brief Verifies forward and backward clock jumps across the widest representable range.
 */
void CheckClockExtremes() {
    using namespace std::chrono_literals;
    nativeAvailable = true;
    const TestBackend         backend;
    std::promise<StatusEvent> events[3];
    auto                      subscription = std::get<StatusSubscription>(backend.Subscribe(
        StatusTopic::CLOCK,
        [&](const StatusEvent& event) {
            if (event.sequence_ <= std::size(events)) {
                events[event.sequence_ - 1].set_value(event);
            }
        },
        {.interval_ = std::chrono::milliseconds::max()}));
    for (std::size_t index = 0; index < std::size(events); ++index) {
        auto event = events[index].get_future();
        Require(event.wait_for(3s) == std::future_status::ready, "Missing clock jump event");
        const auto snapshot = std::get<ClockStatus>(std::get<StatusValue>(event.get().current_));
        using Time          = std::chrono::system_clock::time_point;
        Require(snapshot.utc_ == (index == 1 ? Time::max() : Time::min()), "Unexpected wall time");
        if (index + 1 < std::size(events)) {
            clockAtMaximum = index == 0;
            PublishStatusSignal(StatusTopic::CLOCK);
        }
    }
    Require(subscription.CancelAndWait(3s), "The clock registration did not close");
}

/**
 * @brief Verifies a bounded external drain and a nonblocking callback-initiated drain.
 */
void CheckCancellationDrain() {
    using namespace std::chrono_literals;
    waitDuringUnregister = true;
    const TestBackend                 backend;
    std::optional<StatusSubscription> subscription;
    std::promise<void>                published;
    std::promise<bool>                callbackResult;
    auto                              start     = published.get_future();
    auto                              callback  = callbackResult.get_future();
    auto                              finishing = unregisterStarted.get_future();
    auto                              capture   = std::make_shared<int>(1);
    const std::weak_ptr<int>          retained  = capture;

    subscription.emplace(
        std::get<StatusSubscription>(backend.Subscribe(
            StatusTopic::POWER,
            [&, capture](const StatusEvent&) {
                start.wait();
                callbackResult.set_value(subscription->CancelAndWait(5s));
            },
            {.interval_ = std::chrono::milliseconds::max()})));
    capture.reset();
    published.set_value();

    const bool callbackReturned = callback.wait_for(3s) == std::future_status::ready;
    const bool callbackDeferred = callbackReturned && !callback.get();
    const bool nativeIsStopping = finishing.wait_for(3s) == std::future_status::ready;
    const bool timedOut         = !subscription->CancelAndWait(25ms);
    unregisterAllowed.set_value();
    const bool drained = subscription->CancelAndWait(3s);

    Require(callbackDeferred, "A drain inside a callback must defer cleanup");
    Require(nativeIsStopping && timedOut, "The external drain must honor its timeout");
    Require(drained && retained.expired(), "The completed drain must release all captures");
    Require(subscription->CancelAndWait(0ms), "A completed drain must be idempotent");
}

/**
 * @brief Makes sure cancellation during registration prevents a later native read.
 */
void CheckCancelledRegistration() {
    using namespace std::chrono_literals;
    waitDuringRegistration = true;
    const TestBackend     backend;
    std::promise<void>    initial;
    auto                  startedDelivery = initial.get_future();
    auto                  preparing       = registrationStarted.get_future();
    std::atomic<unsigned> calls{0};
    auto                  subscription = std::get<StatusSubscription>(backend.Subscribe(
        StatusTopic::POWER,
        [&](const StatusEvent&) {
            if (++calls == 1) {
                initial.set_value();
            }
        },
        {.interval_ = std::chrono::milliseconds::max()}));

    // Release the provider even if a check fails so the worker can always clean up.
    const bool delivered = startedDelivery.wait_for(3s) == std::future_status::ready;
    PublishStatusSignal(StatusTopic::POWER, StatusSignal::RECONFIGURE);
    const bool started = preparing.wait_for(3s) == std::future_status::ready;
    const bool pending = !subscription.CancelAndWait(0ms);
    registrationAllowed.set_value();
    const bool drained = subscription.CancelAndWait(3s);

    Require(
        delivered && started && pending && drained,
        "Cancellation did not drain the in-flight registration");
    Require(snapshotReads == 1, "A cancelled registration started a native status read");
    Require(calls == 1, "A cancelled registration delivered a callback");
}

/**
 * @brief Verifies a recovery refresh even when the source still needs sampling.
 */
void CheckSampledRegistrationRecovery() {
    using namespace std::chrono_literals;
    useSampledRegistration = true;
    const TestBackend         backend;
    std::promise<StatusEvent> initial, updated;
    auto                      starting     = initial.get_future();
    auto                      changed      = updated.get_future();
    auto                      subscription = std::get<StatusSubscription>(backend.Subscribe(
        StatusTopic::POWER,
        [&](const StatusEvent& event) {
            (event.reason_ == StatusEventReason::INITIAL ? initial : updated).set_value(event);
        },
        {.interval_ = std::chrono::milliseconds::max()}));

    Require(starting.wait_for(3s) == std::future_status::ready, "Missing initial status snapshot");
    Require(starting.get().source_ == ObservationSource::SAMPLED, "Unexpected initial coverage");
    batteryLevel    = 42;
    nativeAvailable = true;
    Require(
        changed.wait_for(8s) == std::future_status::ready,
        "Reattachment did not refresh the status snapshot");
    const auto update = changed.get();
    Require(subscription.CancelAndWait(3s), "Reattached observation did not drain");
    Require(
        update.source_ == ObservationSource::SAMPLED &&
            update.reason_ == StatusEventReason::CHANGED &&
            std::get<PowerStatus>(std::get<StatusValue>(update.current_)).battery_percent_ == 42,
        "Reattachment changed advertised coverage or delivered a stale snapshot");
}

/**
 * @brief Reproduces cyclic cancellation across status and desktop callback workers.
 */
void CheckCrossCancellation() {
    using namespace std::chrono_literals;
    const TestBackend backend;
    using DesktopWorker = SystemEventWorker<bool>;
    std::optional<StatusSubscription> subscription;
    std::shared_ptr<DesktopWorker>    worker;
    auto                              nativeToken      = std::make_shared<int>(1);
    const std::weak_ptr<int>          retainedNative   = nativeToken;
    std::shared_ptr<void>             registration     = std::move(nativeToken);
    auto                              captures         = std::make_shared<int>(2);
    const std::weak_ptr<int>          retainedCaptures = captures;
    std::atomic<unsigned>             calls{0};
    std::promise<void>                published, statusDone, desktopDone;
    std::promise<void>                statusEntered, desktopEntered, desktopCancelled;
    const auto                        start          = published.get_future().share();
    auto                              first          = statusDone.get_future();
    auto                              second         = desktopDone.get_future();
    auto                              statusReady    = statusEntered.get_future();
    auto                              desktopReady   = desktopEntered.get_future();
    auto                              desktopStopped = desktopCancelled.get_future();

    worker = std::make_shared<DesktopWorker>([&, captures](bool) {
        if (++calls > 2) {
            return;
        }
        desktopEntered.set_value();
        statusReady.wait();
        subscription->Cancel();
        desktopStopped.wait();
        desktopDone.set_value();
    });
    subscription.emplace(
        std::get<StatusSubscription>(backend.Subscribe(
            StatusTopic::POWER,
            [&, captures](const StatusEvent&) {
                ++calls;
                start.wait();
                statusEntered.set_value();
                desktopReady.wait();
                worker->Stop(registration);
                desktopCancelled.set_value();
                statusDone.set_value();
            },
            {.interval_ = std::chrono::milliseconds::max()})));
    captures.reset();
    worker->Start();
    worker->Send(true);
    worker->Send(true);
    published.set_value();

    if (first.wait_for(4s) != std::future_status::ready ||
        second.wait_for(4s) != std::future_status::ready) {
        std::cerr << "Callbacks deadlocked while cancelling each other" << std::endl;
        std::_Exit(1);  // Unwinding the handles would wait for the deadlocked callbacks.
    }
    worker->Stop(registration);
    subscription->Cancel();
    Require(calls == 2, "Cancellation did not suppress the next queued desktop event");
    Require(retainedNative.expired(), "Cancellation leaked the native token");
    Require(retainedCaptures.expired(), "Cancellation leaked application callback captures");
}

/**
 * @brief Replies twice to a test scheduling request, as a faulty native provider might.
 * @param completion Handler passed to the test provider.
 * @return Successful acceptance of the operation.
 */
ActionResult ReplyTwice(const ScheduleCompletion& completion) {
    completion(std::monostate{});
    completion(Unavailable("Duplicate native reply"));
    return std::monostate{};
}

/**
 * @brief Verifies that a schedule callback can cancel, query and submit another operation.
 */
void CheckReentrantSchedule() {
    using namespace std::chrono_literals;
    const TestBackend  backend;
    std::promise<void> entered, release;
    auto               started = entered.get_future();
    auto               allowed = release.get_future();
    auto               watch   = std::get<StatusSubscription>(backend.Subscribe(
        StatusTopic::POWER,
        [&](const StatusEvent&) {
            entered.set_value();
            allowed.wait();
        },
        {.interval_ = std::chrono::milliseconds::max()}));

    unsigned   permissionCalls           = 0;
    unsigned   reminderCalls             = 0;
    bool       reentered                 = false;
    bool       reminderSucceeded         = false;
    bool       releasedInCallbackContext = false;
    auto       capture                   = std::shared_ptr<int>(new int, [&](int* value) {
        releasedInCallbackContext = CallbackContext::Active();
        watch.Cancel();
        delete value;
    });
    const bool active                    = started.wait_for(3s) == std::future_status::ready;
    auto permission = std::async(std::launch::async, [&, capture = std::move(capture)]() mutable {
        return backend.RequestScheduleAccess(
            ScheduleCapability::LOCAL_NOTIFICATION,
            [&, capture = std::move(capture)](ActionResult result) {
                ++permissionCalls;
                watch.Cancel();
                const bool readable =
                    backend.Query(StatusTopic::CLOCK, StatusOperation::READ).availability_ ==
                    Availability::AVAILABLE;
                const auto submitted = backend.ScheduleLocalReminder(
                    {"reentrant", "Test reminder", {}, std::chrono::system_clock::now() + 1h},
                    [&](ActionResult outcome) {
                        ++reminderCalls;
                        reminderSucceeded = std::holds_alternative<std::monostate>(outcome);
                    });
                reentered = readable && std::holds_alternative<std::monostate>(result) &&
                            std::holds_alternative<std::monostate>(submitted);
            });
    });

    // Always unblock the status callback, including when reproducing the wait cycle.
    const bool returned = permission.wait_for(2s) == std::future_status::ready;
    release.set_value();
    const auto result  = permission.get();
    const bool drained = watch.CancelAndWait(3s);
    Require(
        active && returned && drained, "A scheduling callback waited for an active subscription");
    Require(
        reentered && reminderSucceeded && releasedInCallbackContext,
        "Scheduling reentry did not preserve callback context");
    Require(
        std::holds_alternative<std::monostate>(result) && permissionCalls == 1 &&
            reminderCalls == 1,
        "A scheduling request completed more than once");
}

/**
 * @brief Replaces a status subscription from its current callback and receives the new snapshot.
 */
void CheckReentrantSubscriptionReplacement() {
    using namespace std::chrono_literals;
    const TestBackend                 backend;
    std::optional<StatusSubscription> watch;
    std::promise<void>                published;
    std::promise<bool>                replaced, snapshot;
    auto                              publishedHandle = published.get_future();
    auto                              handleReplaced  = replaced.get_future();
    auto                              snapshotRead    = snapshot.get_future();
    const auto                        released        = std::make_shared<std::promise<void>>();
    auto                              captureReleased = released->get_future();
    auto capture = std::shared_ptr<int>(new int, [released](int* value) {
        released->set_value();
        delete value;
    });

    const SubscribeOptions options{.interval_ = std::chrono::milliseconds::max()};
    watch.emplace(
        std::get<StatusSubscription>(backend.Subscribe(
            StatusTopic::POWER,
            [&, capture = std::move(capture)](const StatusEvent&) {
                publishedHandle.wait();
                auto next = backend.Subscribe(
                    StatusTopic::CLOCK,
                    [&](const StatusEvent& event) {
                        snapshot.set_value(
                            event.reason_ == StatusEventReason::INITIAL &&
                            std::holds_alternative<StatusValue>(event.current_));
                    },
                    options);
                if (auto* subscription = std::get_if<StatusSubscription>(&next)) {
                    *watch = std::move(*subscription);
                }
                replaced.set_value(!std::holds_alternative<Error>(next));
            },
            options)));
    published.set_value();

    if (handleReplaced.wait_for(3s) != std::future_status::ready) {
        // The callback may be waiting on its own handle. Unwinding the handle would also wait.
        std::cerr << "Replacing the current status subscription blocked" << std::endl;
        std::_Exit(1);
    }
    Require(handleReplaced.get(), "Reentry failed to start a new status subscription");
    Require(
        snapshotRead.wait_for(3s) == std::future_status::ready && snapshotRead.get(),
        "The reentrant subscription did not deliver its initial snapshot");
    Require(
        captureReleased.wait_for(3s) == std::future_status::ready && watch->CancelAndWait(3s),
        "Reentrant subscription replacement retained callback or native resources");
}

/**
 * @brief Replaces a queued reminder from a superseded reminder's own completion.
 */
void CheckReentrantReminderReplacement() {
    AppleNotificationQueue queue;
    ScheduleCompletion     finishOriginal;
    std::vector<int>       callbacks;
    const auto             submit = [](AppleNotificationQueue::IsCurrent, ScheduleCompletion done) {
        done(std::monostate{});
    };

    queue.Schedule("shared", [&](auto, auto done) { finishOriginal = std::move(done); }, {});
    queue.Schedule("shared", submit, [&](ActionResult) {
        callbacks.push_back(1);
        queue.Schedule("shared", submit, [&](ActionResult) { callbacks.push_back(4); });
        callbacks.push_back(2);
    });
    queue.Schedule("shared", submit, [&](ActionResult) { callbacks.push_back(3); });
    finishOriginal(std::monostate{});
    Require(
        callbacks == std::vector<int>{1, 2, 3, 4},
        "Same-ID reminder completions reentered an active callback");
}

/**
 * @brief Verifies that native scheduling failures return typed errors before callback submission.
 */
void CheckScheduleErrors() {
    using namespace std::chrono_literals;
    rejectScheduling = true;
    const TestBackend backend;
    bool              completed = false;
    const auto        access    = backend.RequestScheduleAccess(
        ScheduleCapability::LOCAL_NOTIFICATION, [&](ActionResult) { completed = true; });
    const auto reminder = backend.ScheduleLocalReminder(
        {"provider-error", "Test reminder", {}, std::chrono::system_clock::now() + 1h},
        [&](ActionResult) { completed = true; });
    Require(
        backend.Query(ScheduleCapability::LOCAL_NOTIFICATION) ==
                Availability::AUTHORIZATION_REQUIRED &&
            std::get<Error>(access).code_ == ErrorCode::PERMISSION_DENIED &&
            std::get<Error>(reminder).code_ == ErrorCode::RESOURCE_EXHAUSTED && !completed,
        "Native scheduling failure did not return the matching portable error");
}

/**
 * @brief Verifies that stale callbacks cannot invalidate or detach a replacement observer.
 */
void CheckRetiredCallbacks() {
    using namespace std::chrono_literals;
    testRetiredCallbacks = true;
    const TestBackend         backend;
    std::promise<StatusEvent> first, update;
    auto                      initial      = first.get_future();
    auto                      next         = update.get_future();
    auto                      oldProvider  = firstRegistration.get_future();
    auto                      newProvider  = replacementRegistration.get_future();
    auto                      subscription = std::get<StatusSubscription>(backend.Subscribe(
        StatusTopic::POWER,
        [&](const StatusEvent& event) {
            if (event.reason_ == StatusEventReason::INITIAL) {
                first.set_value(event);
            } else {
                update.set_value(event);
            }
        },
        {.interval_ = std::chrono::milliseconds::max()}));
    Require(initial.wait_for(2s) == std::future_status::ready, "Missing initial native snapshot");
    Require(initial.get().source_ == ObservationSource::NATIVE, "Initial observer did not attach");
    Require(oldProvider.wait_for(2s) == std::future_status::ready, "Missing original registration");
    const auto oldSignal = oldProvider.get();
    oldSignal(StatusSignal::RECONFIGURE);
    Require(newProvider.wait_for(2s) == std::future_status::ready, "Replacement did not attach");
    const auto newSignal = newProvider.get();

    oldSignal(StatusSignal::INVALIDATED);
    oldSignal(StatusSignal::SOURCE_LOST);
    Require(
        next.wait_for(50ms) == std::future_status::timeout,
        "A retired registration delivered an invalidation or source change");
    batteryLevel = 55;
    newSignal(StatusSignal::REFRESH);
    Require(
        next.wait_for(2s) == std::future_status::ready, "Replacement stopped delivering changes");
    const auto changed = next.get();
    Require(
        changed.reason_ == StatusEventReason::CHANGED &&
            changed.source_ == ObservationSource::NATIVE &&
            std::get<PowerStatus>(std::get<StatusValue>(changed.current_)).battery_percent_ == 55,
        "An old callback interfered with the replacement observer");
}

/**
 * @brief Exercises portable clipboard, USB, audio endpoint and volume contracts.
 */
void CheckPeripherals() {
    using namespace std::chrono_literals;
    const TestBackend      backend;
    const SubscribeOptions options{.interval_ = 20ms};
    Require(
        std::holds_alternative<std::monostate>(backend.SetClipboardText("测试\n")),
        "Valid clipboard text must be accepted");
    Require(
        std::get<std::optional<std::string>>(backend.GetClipboardText()) == "测试\n",
        "Clipboard text must round-trip without modification");
    Require(
        std::holds_alternative<Error>(backend.SetClipboardText(std::string_view("a\0b", 3))),
        "Clipboard text containing a null byte must be rejected");
    Require(
        std::holds_alternative<Error>(backend.SetClipboardText(std::string(65537, 'a'))),
        "Oversized clipboard text must be rejected");
    Require(
        std::get<std::optional<int>>(backend.GetOutputVolume()) == 28,
        "Output volume must use the provider reading");
    Require(
        std::get<std::optional<bool>>(
            backend.HasConnectedAudioDevice(AudioDeviceKind::HEADPHONES)) == false,
        "A reported disconnected headphone jack must remain disconnected");
    Require(
        std::get<std::optional<bool>>(backend.HasMicrophone()) == true &&
            std::get<std::optional<bool>>(backend.HasSpeaker()) == true,
        "Microphone and speaker presence must come from the endpoint inventory");
    Require(
        std::get<std::size_t>(backend.GetCameraCount()) == 0 &&
            !std::get<bool>(backend.HasCamera()) &&
            !std::get<bool>(backend.HasInputDevice(InputDeviceKind::KEYBOARD)),
        "An empty inventory must report no connected hardware");
    Require(
        std::get<Error>(backend.HasInputDevice(InputDeviceKind::TOUCHPAD)).code_ ==
            ErrorCode::UNSUPPORTED,
        "An unreported input role must be distinguished from an empty inventory");

    std::promise<std::size_t> cameraInitial, cameraChanged;
    std::promise<std::size_t> inputInitial, inputChanged;
    auto                      firstCamera = cameraInitial.get_future();
    auto                      nextCamera  = cameraChanged.get_future();
    auto                      firstInput  = inputInitial.get_future();
    auto                      nextInput   = inputChanged.get_future();
    auto                      cameras     = std::get<StatusSubscription>(backend.SubscribeCameras(
        [&](const StatusEvent& event) {
            const auto& value = std::get<CameraStatus>(std::get<StatusValue>(event.current_));
            (event.reason_ == StatusEventReason::INITIAL ? cameraInitial : cameraChanged)
                .set_value(value.device_ids_.size());
        },
        options));
    auto                      input = std::get<StatusSubscription>(backend.SubscribeInputDevices(
        [&](const StatusEvent& event) {
            const auto& value = std::get<InputDevicesStatus>(std::get<StatusValue>(event.current_));
            (event.reason_ == StatusEventReason::INITIAL ? inputInitial : inputChanged)
                .set_value(value.devices_.size());
        },
        options));

    std::promise<ClipboardStatus>       initialClipboard, changedClipboard;
    std::promise<AudioDevicesStatus>    initialDevices, changedDevices;
    std::promise<AudioStatus>           initialAudio, changedAudio;
    std::promise<Error>                 usbError;
    std::promise<std::vector<UsbEvent>> usbEvents;
    auto                                clipboardInitial = initialClipboard.get_future();
    auto                                clipboardChanged = changedClipboard.get_future();
    auto                                devicesInitial   = initialDevices.get_future();
    auto                                devicesChanged   = changedDevices.get_future();
    auto                                audioInitial     = initialAudio.get_future();
    auto                                audioChanged     = changedAudio.get_future();
    auto                                usbFailed        = usbError.get_future();
    auto                                usbChanged       = usbEvents.get_future();

    auto clipboard    = std::get<StatusSubscription>(backend.SubscribeClipboard(
        [&](const StatusEvent& event) {
            const auto& value = std::get<ClipboardStatus>(std::get<StatusValue>(event.current_));
            if (event.reason_ == StatusEventReason::INITIAL) {
                initialClipboard.set_value(value);
            } else if (value.revision_ == 2) {
                changedClipboard.set_value(value);
            }
        },
        options));
    auto audioDevices = std::get<StatusSubscription>(backend.SubscribeAudioDevices(
        [&](const StatusEvent& event) {
            const auto& value = std::get<AudioDevicesStatus>(std::get<StatusValue>(event.current_));
            (event.reason_ == StatusEventReason::INITIAL ? initialDevices : changedDevices)
                .set_value(value);
        },
        options));
    auto audio        = std::get<StatusSubscription>(backend.SubscribeAudioStatus(
        [&](const StatusEvent& event) {
            const auto& value = std::get<AudioStatus>(std::get<StatusValue>(event.current_));
            (event.reason_ == StatusEventReason::INITIAL ? initialAudio : changedAudio)
                .set_value(value);
        },
        options));
    auto usb          = std::get<StatusSubscription>(backend.SubscribeUsbDevices(
        [&](const Result<std::vector<UsbEvent>>& result) {
            if (const auto* error = std::get_if<Error>(&result)) {
                usbError.set_value(*error);
            } else {
                usbEvents.set_value(std::get<std::vector<UsbEvent>>(result));
            }
        },
        options));
    Require(
        clipboardInitial.wait_for(2s) == std::future_status::ready &&
            clipboardInitial.get().revision_ == 0,
        "Missing initial clipboard revision");
    Require(
        devicesInitial.wait_for(2s) == std::future_status::ready &&
            devicesInitial.get().devices_.front().id_ == "headphones",
        "Audio endpoints must have a stable order");
    Require(
        audioInitial.wait_for(2s) == std::future_status::ready &&
            audioInitial.get().volume_percent_ == 28,
        "Missing initial volume");

    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (!usbBaselineRead && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(5ms);
    }
    Require(usbBaselineRead.load(), "USB subscription must take an initial inventory");
    Require(
        firstCamera.wait_for(2s) == std::future_status::ready && firstCamera.get() == 0 &&
            firstInput.wait_for(2s) == std::future_status::ready && firstInput.get() == 0,
        "Camera and input subscriptions must report their initial inventories");
    Require(
        usbChanged.wait_for(25ms) == std::future_status::timeout,
        "Existing USB devices must not produce a new attachment");
    peripheralPhase = 1;
    Require(
        nextCamera.wait_for(2s) == std::future_status::ready && nextCamera.get() == 1 &&
            nextInput.wait_for(2s) == std::future_status::ready && nextInput.get() == 1 &&
            std::get<bool>(backend.HasCamera()) &&
            std::get<bool>(backend.HasInputDevice(InputDeviceKind::KEYBOARD)),
        "Attached devices must appear in the subscriptions and snapshots");
    Require(
        usbFailed.wait_for(2s) == std::future_status::ready,
        "USB errors must be reported to the subscriber");
    Require(
        devicesChanged.wait_for(2s) == std::future_status::ready &&
            devicesChanged.get().devices_.front().connected_ == true,
        "Headphone connection changes must reach the subscriber");
    Require(
        audioChanged.wait_for(2s) == std::future_status::ready &&
            audioChanged.get().volume_percent_ == 57,
        "Volume changes must reach the subscriber");
    peripheralPhase = 2;
    Require(
        clipboardChanged.wait_for(2s) == std::future_status::ready,
        "Clipboard changes must be observable as revision metadata");
    Require(
        usbChanged.wait_for(2s) == std::future_status::ready,
        "USB changes must be reported after inventory recovery");
    const auto events = usbChanged.get();
    Require(
        events.size() == 2 && events[0].kind_ == UsbEventKind::DETACHED &&
            events[0].device_.id_ == "first" && events[1].kind_ == UsbEventKind::ATTACHED &&
            events[1].device_.id_ == "second",
        "USB recovery must diff against the last successful inventory");
}

/**
 * @brief Verifies that address order and duplicate records do not produce change events.
 */
void CheckNetworkInterfaces() {
    using namespace std::chrono_literals;
    const TestBackend backend;
    const auto  initialSnapshot = std::get<NetworkInterfacesStatus>(backend.GetNetworkInterfaces());
    const auto& entry           = initialSnapshot.interfaces_.front();
    Require(
        entry.id_ == "ethernet" && !entry.mac_address_ && entry.addresses_.size() == 2 &&
            entry.addresses_.front().address_ == "192.0.2.1" &&
            entry.addresses_.back().scope_id_ == 7,
        "The inventory must preserve reported scopes and normalize ordering and duplicates");

    std::promise<void>        initial;
    std::promise<std::string> changed;
    auto                      first = initial.get_future();
    auto                      next  = changed.get_future();
    auto subscription = std::get<StatusSubscription>(backend.SubscribeNetworkInterfaces(
        [&](const StatusEvent& event) {
            if (event.reason_ == StatusEventReason::INITIAL) {
                initial.set_value();
            } else if (event.reason_ == StatusEventReason::CHANGED) {
                const auto& status =
                    std::get<NetworkInterfacesStatus>(std::get<StatusValue>(event.current_));
                changed.set_value(status.interfaces_.front().addresses_.front().address_);
            }
        },
        {.interval_ = 20ms}));
    Require(
        first.wait_for(2s) == std::future_status::ready,
        "Interface subscription must deliver an initial snapshot");
    networkPhase = 1;
    Require(
        std::get<NetworkInterfacesStatus>(backend.GetNetworkInterfaces()) == initialSnapshot &&
            next.wait_for(100ms) == std::future_status::timeout,
        "Reordering and duplicate suppression must preserve the existing snapshot");
    networkPhase = 2;
    Require(
        next.wait_for(2s) == std::future_status::ready && next.get() == "192.0.2.2",
        "An assigned address change must reach the subscriber");
    Require(subscription.CancelAndWait(2s), "The interface subscription did not drain");
}

}  // namespace

/**
 * @brief Provides the test observer instead of linking a native desktop provider.
 * @return Immutable status adapter for this executable.
 */
const XOS::Platform::Internal::StatusAdapter& XOS::Platform::Internal::NativeStatusAdapter() {
    if (useAccuracyFixture) {
        return Tests::StatusAccuracyAdapter();
    }
    static const StatusAdapter adapter{
        .power_              = ReadPower,
        .clock_              = ReadExtremeClock,
        .audio_              = ReadAudio,
        .status_source_      = ExpectedSource,
        .observe_            = ObservePower,
        .clipboard_          = ReadClipboardRevision,
        .read_clipboard_     = ReadClipboardText,
        .write_clipboard_    = WriteClipboardText,
        .usb_                = ReadUsb,
        .audio_devices_      = ReadAudioDevices,
        .supports_status_    = SupportsTestStatus,
        .cameras_            = ReadCameras,
        .input_devices_      = ReadInputDevices,
        .network_interfaces_ = ReadNetworkInterfaces};
    return adapter;
}

/**
 * @brief Supplies inline and duplicate scheduling replies to the public API regression.
 * @return Scheduling adapter without any system side effects.
 */
const XOS::Platform::Internal::ScheduleAdapter& XOS::Platform::Internal::NativeScheduleAdapter() {
    static const ScheduleAdapter adapter{
        .query_ =
            [](ScheduleCapability) {
                if (rejectScheduling) {
                    throw std::system_error(std::make_error_code(std::errc::permission_denied));
                }
                return Availability::UNSUPPORTED;
            },
        .access_ =
            [](ScheduleCapability, ScheduleCompletion completion) {
                if (rejectScheduling) {
                    throw std::system_error(std::make_error_code(std::errc::permission_denied));
                }
                return ReplyTwice(completion);
            },
        .schedule_ =
            [](const LocalReminder&, ScheduleCompletion completion) {
                if (rejectScheduling) {
                    throw std::bad_alloc();
                }
                return ReplyTwice(completion);
            }};
    return adapter;
}

/**
 * @brief Verifies discovery and recovery with periodic snapshot reads disabled.
 * @param argc Number of test arguments.
 * @param argv Test arguments selecting the peripheral tests or native recovery.
 * @return Zero on success or nonzero when the worker violates the contract.
 */
int main(int argc, char** argv) {
    using namespace std::chrono_literals;
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--status-accuracy") {
            useAccuracyFixture = true;
            Tests::CheckStatusAccuracy(TestBackend{});
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--unsupported") {
            CheckUnsupportedStatus();
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--read-recovery") {
            CheckReadRecovery();
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--resource-recovery") {
            CheckReadRecovery(true);
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--clock-extremes") {
            CheckClockExtremes();
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--cancel-drain") {
            CheckCancellationDrain();
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--cancel-registration") {
            CheckCancelledRegistration();
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--sampled-registration-recovery") {
            CheckSampledRegistrationRecovery();
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--cross-cancel") {
            CheckCrossCancellation();
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--schedule-reentry") {
            CheckReentrantSchedule();
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--schedule-errors") {
            CheckScheduleErrors();
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--reminder-reentry") {
            CheckReentrantReminderReplacement();
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--subscription-reentry") {
            CheckReentrantSubscriptionReplacement();
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--retired-callbacks") {
            CheckRetiredCallbacks();
            return 0;
        }
        if (argc > 1 && std::string_view(argv[1]) == "--peripherals") {
            CheckPeripherals();
            return 0;
        }
        if (argc > 1 && std::string_view(argv[1]) == "--network-interfaces") {
            CheckNetworkInterfaces();
            return 0;
        }
        const TestBackend         backend;
        std::promise<StatusEvent> first;
        std::promise<StatusEvent> recovered;
        auto                      initial      = first.get_future();
        auto                      upgraded     = recovered.get_future();
        auto                      retry        = firstRetry.get_future();
        auto                      subscription = std::get<StatusSubscription>(backend.Subscribe(
            StatusTopic::POWER,
            [&](const StatusEvent& event) {
                if (event.reason_ == StatusEventReason::INITIAL) {
                    first.set_value(event);
                } else if (event.reason_ == StatusEventReason::SOURCE_CHANGED) {
                    recovered.set_value(event);
                }
            },
            {.interval_ = std::chrono::milliseconds::max()}));

        Require(initial.wait_for(3s) == std::future_status::ready, "Missing initial snapshot");
        Require(initial.get().source_ == ObservationSource::SAMPLED, "Expected sampled fallback");
        Require(retry.wait_for(8s) == std::future_status::ready, "Native discovery did not retry");
        nativeAvailable = true;
        Require(
            upgraded.wait_for(8s) == std::future_status::ready, "Native discovery did not resume");
        const auto active = upgraded.get();
        subscription.Cancel();
        Require(active.source_ == ObservationSource::NATIVE, "Expected native observation");
        Require(active.sequence_ == 2 && snapshotReads == 2, "Failed retry performed a sample");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
