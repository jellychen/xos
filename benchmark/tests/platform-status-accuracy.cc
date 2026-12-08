/**
 * @file platform-status-accuracy.cc
 * @brief Verifies exact state and subscription payloads for the platform status topics.
 */

#include "platform-status-accuracy.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace XOS::Platform::Tests {
namespace {

using namespace std::chrono_literals;
using namespace Internal;

/**
 * @brief Binds a public topic to an initial snapshot and its next observed value.
 */
struct TopicCase {
    const char* name_;
    StatusTopic topic_;
    StatusValue before_;
    StatusValue after_;
};

/**
 * @brief Independent expected values in public topic order.
 */
const std::array kCases{
    TopicCase(
        "trash",
        StatusTopic::TRASH,
        TrashStatus{TrashState::EMPTY},
        TrashStatus{TrashState::NON_EMPTY}
        ),
    TopicCase(
        "power",
        StatusTopic::POWER,
        PowerStatus{.battery_percent_ = 32, .external_power_ = false},
        PowerStatus{.battery_percent_ = 33, .external_power_ = true}
        ),
    TopicCase(
        "clock",
        StatusTopic::CLOCK,
        ClockStatus{std::chrono::system_clock::time_point{8s}, "UTC"},
        ClockStatus{std::chrono::system_clock::time_point{88s}, "Europe/Paris"}
        ),
    TopicCase(
        "Bluetooth",
        StatusTopic::BLUETOOTH,
        BluetoothStatus{BluetoothState::OFF},
        BluetoothStatus{BluetoothState::ON}
        ),
    TopicCase(
        "audio",
        StatusTopic::AUDIO,
        AudioStatus{24, false, "device-a"},
        AudioStatus{61, true, "device-b"}
        ),
    TopicCase(
        "Wi-Fi",
        StatusTopic::WIFI,
        WifiStatus{.connected_ = true, .rssi_dbm_ = -65},
        WifiStatus{.connected_ = true, .rssi_dbm_ = -45}
        ),
    TopicCase(
        "display",
        StatusTopic::DISPLAY,
        DisplayStatus{25, "panel"},
        DisplayStatus{75, "panel"}
        ),
    TopicCase(
        "calendar",
        StatusTopic::CALENDAR,
        CalendarStatus{Availability::AUTHORIZATION_REQUIRED, Availability::UNSUPPORTED},
        CalendarStatus{Availability::AVAILABLE, Availability::UNSUPPORTED}
        ),
    TopicCase(
        "pointer",
        StatusTopic::POINTER,
        PointerPosition{1.5, -2.0},
        PointerPosition{17.0, 5.25}
        ),
    TopicCase("clipboard", StatusTopic::CLIPBOARD, ClipboardStatus{41},
        ClipboardStatus{42}
        ),
    TopicCase(
        "USB",
        StatusTopic::USB,
        UsbStatus{},
        UsbStatus{{UsbDevice{"usb-a", 0x0023, 0x0042}}}
        ),
    TopicCase(
        "audio devices",
        StatusTopic::AUDIO_DEVICES,
        AudioDevicesStatus{{AudioDevice{.id_ = "headphones", .connected_ = false}}},
        AudioDevicesStatus{{AudioDevice{.id_ = "headphones", .connected_ = true}}}
        ),
    TopicCase(
        "cameras",
        StatusTopic::CAMERAS,
        CameraStatus{{"camera-a"}},
        CameraStatus{{"camera-a", "camera-b"}}
        ),
    TopicCase(
        "input devices",
        StatusTopic::INPUT_DEVICES,
        InputDevicesStatus{.supported_kinds_ = {InputDeviceKind::KEYBOARD}},
        InputDevicesStatus{{InputDevice{"keyboard-a", "Keyboard"}}, {InputDeviceKind::KEYBOARD}}
        ),
    TopicCase(
        "network interfaces",
        StatusTopic::NETWORK_INTERFACES,
        NetworkInterfacesStatus{{NetworkInterface{.id_ = "eth-a", .up_ = false}}},
        NetworkInterfacesStatus{{NetworkInterface{.id_ = "eth-a", .up_ = true}}}
        ),
    TopicCase(
        "input method",
        StatusTopic::INPUT_METHOD,
        InputMethodStatus{"engine-a", "mode-a", "Engine A"},
        InputMethodStatus{"engine-a", "mode-b", "Engine A"}
        )
};

/**
 * @brief Controls the value returned by fixture reads for the current test case.
 */
enum class Phase {
    INITIAL,
    DUPLICATE,
    CHANGED,
    SWITCHED,
    FAILED,
    RECOVERED
};

/**
 * @brief Test-controlled snapshot phase, observation source and completed native reads.
 */
std::atomic           phase{Phase::INITIAL};
std::atomic           useNative{true};
std::atomic<unsigned> reads{0};

/**
 * @brief Fails a test with the exact topic and violated contract.
 * @param condition Assertion to check.
 * @param test Current fixture.
 * @param message Description of the contract under test.
 */
void Require(bool condition, const TopicCase& test, const char* message) {
    if (!condition) {
        throw std::runtime_error(std::string(test.name_) + ": " + message);
    }
}

/**
 * @brief Supplies the value for one topic and records when a refresh actually read it.
 * @tparam Snapshot Status type returned by the provider.
 * @tparam Topic Topic represented by the reader.
 * @return Fixture status or a controlled provider failure.
 */
template <typename Snapshot, StatusTopic Topic>
Result<Snapshot> ReadFixture() {
    const auto& test    = kCases.at(static_cast<std::size_t>(Topic));
    const auto  current = phase.load();
    if (current == Phase::FAILED) {
        ++reads;
        return Unavailable("Fixture temporarily disconnected");
    }
    auto value = std::get<Snapshot>(
        current == Phase::INITIAL || current == Phase::DUPLICATE ? test.before_ : test.after_);
    if constexpr (Topic == StatusTopic::INPUT_METHOD) {
        if (current == Phase::DUPLICATE) {
            value.name_ = "Localized Engine A";
        } else if (current == Phase::SWITCHED || current == Phase::RECOVERED) {
            value = {"engine-b", "mode-b", "Engine B"};
        }
    }
    ++reads;
    return value;
}

/**
 * @brief Runs one topic through initial, duplicate, changed, failed and recovered snapshots.
 * @param backend Backend using the controlled fixture.
 * @param test Expected topic and snapshots.
 * @param source Observation source to exercise.
 */
void CheckTopic(const Backend& backend, const TopicCase& test, ObservationSource source) {
    phase              = Phase::INITIAL;
    useNative          = source == ObservationSource::NATIVE;
    const auto read    = backend.Query(test.topic_, StatusOperation::READ);
    const auto watch   = backend.Query(test.topic_, StatusOperation::SUBSCRIBE);
    const auto initial = Result<StatusValue>(test.before_);
    Require(
        read.availability_ == Availability::AVAILABLE && !read.observation_ &&
            watch.availability_ == Availability::AVAILABLE && watch.observation_ == source &&
            backend.GetStatus(test.topic_) == initial,
        test,
        "query and read must agree with the fixture");
    if (test.topic_ == StatusTopic::INPUT_METHOD) {
        Require(
            backend.GetInputMethod() ==
                Result<InputMethodStatus>(std::get<InputMethodStatus>(test.before_)),
            test,
            "typed and generic input method reads differ");
    }

    std::mutex               mutex;
    std::condition_variable  delivered;
    std::vector<StatusEvent> events;
    const StatusCallback     callback = [&](const StatusEvent& event) {
        std::lock_guard lock(mutex);
        events.push_back(event);
        delivered.notify_all();
    };
    const SubscribeOptions options{
        .interval_ = useNative ? std::chrono::milliseconds::max() : 15ms};
    auto subscription = std::get<StatusSubscription>(
        test.topic_ == StatusTopic::INPUT_METHOD
            ? backend.SubscribeInputMethod(callback, options)
            : backend.Subscribe(test.topic_, callback, options));

    // Count all deliveries so unsolicited events cannot be hidden by a promise that accepts one
    // value.
    const auto await = [&](std::size_t index) {
        std::unique_lock lock(mutex);
        Require(
            delivered.wait_for(lock, 2s, [&] { return events.size() > index; }),
            test,
            "expected callback did not arrive");
        return events.at(index);
    };
    const auto verify = [&](const StatusEvent&                        event,
                            std::uint64_t                             number,
                            StatusEventReason                         reason,
                            const std::optional<Result<StatusValue>>& previous,
                            const Result<StatusValue>&                current) {
        Require(
            event.topic_ == test.topic_ && event.sequence_ == number && event.source_ == source &&
                event.reason_ == reason && event.previous_ == previous && event.current_ == current,
            test,
            "callback payload, reason, sequence or source differed from the fixture");
    };
    const auto first = await(0);
    verify(first, 1, StatusEventReason::INITIAL, std::nullopt, initial);

    const auto previousReads = reads.load();
    phase                    = Phase::DUPLICATE;
    PublishStatusSignal(test.topic_);
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (reads == previousReads && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(1ms);
    }
    Require(reads > previousReads, test, "subscription did not refresh the duplicate snapshot");

    const auto updated = Result<StatusValue>(test.after_);
    phase              = Phase::CHANGED;
    PublishStatusSignal(test.topic_);
    const auto changed = await(1);
    verify(changed, 2, StatusEventReason::CHANGED, initial, updated);
    Require(changed.observed_at_ >= first.observed_at_, test, "observations are not monotonic");

    std::size_t expected      = 2;
    auto        beforeFailure = updated;
    if (test.topic_ == StatusTopic::INPUT_METHOD) {
        beforeFailure = StatusValue(InputMethodStatus{"engine-b", "mode-b", "Engine B"});
        phase         = Phase::SWITCHED;
        PublishStatusSignal(test.topic_);
        verify(await(expected), expected + 1, StatusEventReason::CHANGED, updated, beforeFailure);
        ++expected;
    }
    if (test.topic_ != StatusTopic::CLOCK) {
        const auto unavailable =
            Result<StatusValue>(Unavailable("Fixture temporarily disconnected"));
        phase = Phase::FAILED;
        PublishStatusSignal(test.topic_);
        verify(
            await(expected), expected + 1, StatusEventReason::CHANGED, beforeFailure, unavailable);
        ++expected;
        phase = Phase::RECOVERED;
        PublishStatusSignal(test.topic_);
        verify(
            await(expected), expected + 1, StatusEventReason::CHANGED, unavailable, beforeFailure);
        ++expected;
    }

    Require(subscription.CancelAndWait(2s), test, "cancellation did not drain");
    phase = Phase::INITIAL;
    PublishStatusSignal(test.topic_);
    std::unique_lock lock(mutex);
    Require(
        events.size() == expected &&
            !delivered.wait_for(lock, 25ms, [&] { return events.size() != expected; }),
        test,
        "unexpected duplicate or post-cancellation callback");
}

}  // namespace

/**
 * @brief Supplies every status reader and a native relay controlled by the accuracy tests.
 * @return Immutable adapter valid for the test process.
 */
const StatusAdapter& StatusAccuracyAdapter() {
    static const StatusAdapter adapter{
        .trash_ = ReadFixture<TrashStatus, StatusTopic::TRASH>,
        .power_ = ReadFixture<PowerStatus, StatusTopic::POWER>,
        .clock_ =
            [](ClockStatus& clock) {
                clock = std::get<ClockStatus>(ReadFixture<ClockStatus, StatusTopic::CLOCK>());
            },
        .bluetooth_ = ReadFixture<BluetoothStatus, StatusTopic::BLUETOOTH>,
        .audio_     = ReadFixture<AudioStatus, StatusTopic::AUDIO>,
        .wifi_      = ReadFixture<WifiStatus, StatusTopic::WIFI>,
        .display_   = ReadFixture<DisplayStatus, StatusTopic::DISPLAY>,
        .calendar_  = ReadFixture<CalendarStatus, StatusTopic::CALENDAR>,
        .pointer_   = ReadFixture<PointerPosition, StatusTopic::POINTER>,
        .status_source_ =
            [](StatusTopic) {
                return useNative ? ObservationSource::NATIVE : ObservationSource::SAMPLED;
            },
        .observe_ = [](StatusTopic topic, SignalStatus signal) -> NativeObservation {
            return useNative
                       ? NativeObservation{ObservationSource::NATIVE, ListenForStatusSignals(topic, std::move(signal))}
                       : NativeObservation{};
        },
        .clipboard_     = ReadFixture<ClipboardStatus, StatusTopic::CLIPBOARD>,
        .usb_           = ReadFixture<UsbStatus, StatusTopic::USB>,
        .audio_devices_ = ReadFixture<AudioDevicesStatus, StatusTopic::AUDIO_DEVICES>,
        .cameras_       = ReadFixture<CameraStatus, StatusTopic::CAMERAS>,
        .input_devices_ = ReadFixture<InputDevicesStatus, StatusTopic::INPUT_DEVICES>,
        .network_interfaces_ =
            ReadFixture<NetworkInterfacesStatus, StatusTopic::NETWORK_INTERFACES>,
        .input_method_ = ReadFixture<InputMethodStatus, StatusTopic::INPUT_METHOD>};
    return adapter;
}

/**
 * @brief Verifies all public status topics and the input method sampling fallback.
 * @param backend Backend connected to the accuracy fixture.
 */
void CheckStatusAccuracy(const Backend& backend) {
    static_assert(kCases.size() == std::variant_size_v<StatusValue>);
    for (const auto& test : kCases) {
        CheckTopic(backend, test, ObservationSource::NATIVE);
    }
    CheckTopic(backend, kCases.back(), ObservationSource::SAMPLED);
}

}  // namespace XOS::Platform::Tests
