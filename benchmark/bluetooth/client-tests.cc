/**
 * @file client-tests.cc
 * @brief Exercises the client through a deterministic Bluetooth transport.
 */

#include "unsupported-tests.h"

#if !defined(XOS_BLUETOOTH_NO_THREADS)
#include "components/bluetooth/backend.h"
#include "components/bluetooth/backend/host-reply.h"
#include "components/bluetooth/bluetooth.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <semaphore>
#include <stdexcept>
#include <thread>

namespace {

using namespace XOS::Bluetooth;
using namespace std::chrono_literals;

/**
 * @brief Standard Battery Service UUID used to validate canonicalization.
 */
constexpr std::string_view kBatteryService = "0000180f-0000-1000-8000-00805f9b34fb";
/**
 * @brief Standard Battery Level UUID used to validate canonicalization.
 */
constexpr std::string_view kBatteryLevel = "00002a19-0000-1000-8000-00805f9b34fb";

/**
 * @brief Stops the test with its failed condition, including in release builds.
 * @param passed Whether the test condition succeeded.
 * @param message Description of the failing condition.
 */
void Require(bool passed, std::string_view message) {
    if (!passed) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

/**
 * @brief Emulates a single BLE device without needing hardware or OS permission.
 */
class TestBackend final : public Backend {
public:

    /**
     * @brief Configures the number of matching devices and optional destruction observation.
     * @param deviceCount Number of devices advertising the test service.
     * @param destroyed Optional promise that outlives the test backend.
     */
    explicit TestBackend(std::size_t deviceCount = 1, std::promise<void>* destroyed = nullptr)
        : device_count_(deviceCount), destroyed_(destroyed) {
    }

    /**
     * @brief Signals tests that the transport itself has been released.
     */
    ~TestBackend() override {
        if (destroyed_) {
            destroyed_->set_value();
        }
    }

    /**
     * @brief Reports a ready and authorized simulated adapter.
     * @return Ready adapter state.
     */
    Result<AdapterStatus> GetStatus() override {
        return AdapterStatus{Presence::PRESENT, Power::ON, Access::ALLOWED};
    }

    /**
     * @brief Returns a known device after a short delay.
     * @param duration Ignored BLE scan duration.
     * @return Single named peripheral.
     */
    Result<std::vector<Device>> Scan(std::chrono::milliseconds duration) override {
        (void)duration;
        if (std::exchange(hold_scan_, false)) {
            scan_started_.set_value();
            if (!scan_gate_.try_acquire_for(5s)) {
                return Error::TIMEOUT;
            }
        }
        std::vector<Device> devices;
        for (std::size_t index = 0; index < device_count_; ++index) {
            devices.push_back(
                {index == 0 ? "test-device" : std::to_string(index),
                 "Test Battery",
                 -48,
                 {std::string(kBatteryService)}});
        }
        return devices;
    }

    /**
     * @brief Connects to the simulated device by its scan ID.
     * @param deviceId Opaque ID returned by the test scan.
     * @return Success only for the simulated peer.
     */
    Action Connect(const std::string& deviceId) override {
        if (deviceId != "test-device") {
            return Error::NOT_FOUND;
        }
        connected_ = true;
        BeginNotifications();
        return std::monostate{};
    }

    /**
     * @brief Clears the simulated link and wakes notification waits.
     * @return Successful disconnect.
     */
    Action Disconnect() override {
        connected_ = false;
        ReportDisconnected();
        return std::monostate{};
    }

    /**
     * @brief Returns the test device's current GATT table.
     * @return Simulated services or the configured discovery failure.
     */
    Result<std::vector<Service>> GetServices() override {
        return connected_ ? services_ : Result<std::vector<Service>>(Error::DISCONNECTED);
    }

    /**
     * @brief Replaces the GATT table or sets a discovery failure between commands.
     * @param services New services or a simulated error.
     */
    void SetServices(Result<std::vector<Service>>&& services) {
        services_ = std::move(services);
    }

    /**
     * @brief Reads the value from the canonical Battery Level characteristic.
     * @param serviceUuid Canonical containing service UUID.
     * @param characteristicUuid Canonical GATT characteristic UUID.
     * @return Simulated characteristic value or lookup error.
     */
    Result<Bytes> Read(std::string_view serviceUuid, std::string_view characteristicUuid) override {
        if (!connected_) {
            return Error::DISCONNECTED;
        }
        if (serviceUuid != kBatteryService || characteristicUuid != kBatteryLevel) {
            return Error::NOT_FOUND;
        }
        return Bytes{84};
    }

    /**
     * @brief Delivers a different update from the payload supplied by the caller.
     * @param serviceUuid Canonical containing service UUID.
     * @param characteristicUuid Canonical GATT characteristic UUID.
     * @param value Value supplied to the write operation.
     * @param mode Selected write mode.
     * @return Success if the asynchronous call owns its arguments and normalized IDs.
     */
    Action Write(
        std::string_view              serviceUuid,
        std::string_view              characteristicUuid,
        std::span<const std::uint8_t> value,
        WriteMode                     mode) override {
        while (!may_write_.load()) {
            std::this_thread::sleep_for(1ms);
        }
        const std::uint8_t expected = mode == WriteMode::WITH_RESPONSE ? 13 : 12;
        if (serviceUuid != kBatteryService || characteristicUuid != kBatteryLevel ||
            value.size() != 1 || value.front() != expected) {
            return Error::INVALID_ARGUMENT;
        }
        Emit(static_cast<std::uint8_t>(expected + 1));
        return std::monostate{};
    }

    /**
     * @brief Accepts enabling or disabling the known test characteristic's notifications.
     * @param serviceUuid Canonical containing service UUID.
     * @param characteristicUuid Canonical characteristic UUID.
     * @param enabled Whether to start receiving updates.
     * @return Success only for a valid characteristic on the active connection.
     */
    Action SetNotifications(
        std::string_view serviceUuid,
        std::string_view characteristicUuid,
        bool             enabled) override {
        (void)enabled;
        const auto value = Read(serviceUuid, characteristicUuid);
        return value ? Action(std::monostate{}) : Action(value.GetError());
    }

    /**
     * @brief Pauses the next scan so queue admission can be checked deterministically.
     * @return Future that becomes ready once the scan is holding the transport.
     */
    std::future<void> HoldNextScan() {
        hold_scan_ = true;
        return scan_started_.get_future();
    }

    /**
     * @brief Lets the paused scan complete.
     */
    void ReleaseScan() {
        scan_gate_.release();
    }

    /**
     * @brief Feeds a test byte into the current connection's notification queue.
     * @param value Payload of the simulated incoming event.
     */
    void Emit(std::uint8_t value) {
        PublishNotification(
            {std::string(kBatteryService), std::string(kBatteryLevel), Bytes{value}});
    }

    /**
     * @brief Allows the pending test write to inspect its asynchronously owned inputs.
     */
    void AllowWrite() {
        may_write_ = true;
    }

private:

    /**
     * @brief Current GATT discovery result, configurable while the client is idle.
     */
    Result<std::vector<Service>> services_ = std::vector<Service>{
        {
         .uuid_            = std::string(kBatteryService),
         .characteristics_ = {{.uuid_ = std::string(kBatteryLevel)}},
         }
    };
    /**
     * @brief Count of matching devices to return from the scan.
     */
    std::size_t device_count_;
    /**
     * @brief Optional observer of backend destruction in lifetime tests.
     */
    std::promise<void>* destroyed_;
    /**
     * @brief One-shot marker, arrival signal and release gate for queue admission tests.
     */
    bool                  hold_scan_ = false;
    std::promise<void>    scan_started_;
    std::binary_semaphore scan_gate_{0};
    /**
     * @brief Active link accessed only through the serialized client operations.
     */
    bool connected_ = false;
    /**
     * @brief Synchronizes the input-lifetime check with the asynchronous writer.
     */
    std::atomic_bool may_write_ = false;
};

/**
 * @brief Checks sync and async client calls, input lifetime and notification wakeups.
 */
void CheckSession() {
    auto   implementation = std::make_unique<TestBackend>();
    auto&  backend        = *implementation;
    Client client(std::move(implementation));
    auto   status = client.GetStatus();
    Require(status && status.Value().power_ == Power::ON, "ready status");
    Require(client.Scan(0ms).GetError() == Error::INVALID_ARGUMENT, "invalid scan duration");
    Require(client.Read("bad", "2a19").GetError() == Error::INVALID_ARGUMENT, "invalid UUID");
    Require(client.WaitForNotification(0ms).GetError() == Error::DISCONNECTED, "inactive stream");

    auto devices = client.ScanAsync(20ms).get();
    Require(devices && devices.Value().size() == 1, "async scan result");
    Require(static_cast<bool>(client.ConnectAsync(devices.Value().front()).get()), "async connect");
    Require(static_cast<bool>(client.Subscribe("180F", "2A19")), "subscribe shorthand");
    auto value = client.Read("180F", "2A19");
    Require(value && value.Value() == Bytes{84}, "short UUID read");
    Require(client.WaitForNotification(0ms).GetError() == Error::TIMEOUT, "empty stream times out");

    auto waiting = client.WaitForNotificationAsync(1s);
    auto write   = [&] {
        const Bytes       payload{12};
        const std::string service = "0000180F-0000-1000-8000-00805F9B34FB";
        return client.WriteAsync(service, "00002A19", payload, WriteMode::WITHOUT_RESPONSE);
    }();
    backend.AllowWrite();
    Require(static_cast<bool>(write.get()), "async write owns input buffers");
    const auto update = waiting.get();
    Require(update && update.Value().value_ == Bytes{13}, "notification arrives while writing");
    Require(
        static_cast<bool>(client.UnsubscribeAsync("180F", "2A19").get()),
        "async unsubscribe shorthand");

    auto closing = client.WaitForNotificationAsync(2s);
    Require(static_cast<bool>(client.Disconnect()), "disconnect succeeds");
    Require(closing.get().GetError() == Error::DISCONNECTED, "disconnect wakes notification wait");
}

/**
 * @brief Checks that an outstanding future keeps the native session alive.
 */
void CheckFutureLifetime() {
    std::promise<void> destroyed;
    auto               released   = destroyed.get_future();
    auto               completion = [&] {
        Client client(std::make_unique<TestBackend>(1, &destroyed));
        return client.ScanAsync(5ms);
    }();
    Require(
        released.wait_for(2s) == std::future_status::ready,
        "completed future does not retain the transport");
    auto result = completion.get();
    Require(
        result && result.Value().front().name_ == "Test Battery", "future survives client release");
}

/**
 * @brief Checks asynchronous FIFO, bounded admission and non-blocking future destruction.
 */
void CheckCommandQueue() {
    auto   implementation = std::make_unique<TestBackend>();
    auto&  backend        = *implementation;
    auto   started        = backend.HoldNextScan();
    Client client(std::move(implementation));
    auto   scan = client.ScanAsync();
    Require(started.wait_for(2s) == std::future_status::ready, "scan holds the command worker");

    // Discarding the connect future must return while the scan is still held.
    Device device;
    device.id_ = "test-device";
    (void)client.ConnectAsync(device);
    auto                                            read = client.ReadAsync("180F", "2A19");
    std::vector<std::future<Result<AdapterStatus>>> queued;
    for (int index = 0; index < 62; ++index) {
        queued.push_back(client.GetStatusAsync());
    }
    auto overflow = client.GetStatusAsync();
    Require(overflow.wait_for(0ms) == std::future_status::ready, "backpressure is immediate");
    Require(overflow.get().GetError() == Error::BUSY, "queue reports BUSY when full");
    backend.ReleaseScan();
    Require(static_cast<bool>(scan.get()), "first command completes");
    auto value = read.get();
    Require(value && value.Value() == Bytes{84}, "read runs after queued connect");
    for (auto& future : queued) {
        Require(static_cast<bool>(future.get()), "admitted request completes");
    }
}

/**
 * @brief Checks deadlines, notification ordering and client shutdown with pending waits.
 */
void CheckNotificationWaits() {
    std::future<Result<Notification>> pendingOnShutdown;
    {
        auto   implementation = std::make_unique<TestBackend>();
        auto&  backend        = *implementation;
        Client client(std::move(implementation));
        Require(static_cast<bool>(client.ConnectToService("180F")), "connect by service");
        auto first   = client.WaitForNotificationAsync(2s);
        auto shorter = client.WaitForNotificationAsync(15ms);
        auto second  = client.WaitForNotificationAsync(2s);
        Require(
            shorter.wait_for(1s) == std::future_status::ready, "short deadline behind long wait");
        Require(shorter.get().GetError() == Error::TIMEOUT, "short waiter times out");
        backend.Emit(1);
        backend.Emit(2);
        Require(
            first.get().Value().value_ == Bytes{1}, "first waiting future receives first event");
        Require(second.get().Value().value_ == Bytes{2}, "second future receives second event");

        auto oldLink = client.WaitForNotificationAsync(2s);
        Require(static_cast<bool>(client.Disconnect()), "close current link");
        Require(
            static_cast<bool>(client.ConnectToServiceAsync("180f").get()), "reconnect by service");
        backend.Emit(3);
        Require(
            oldLink.get().GetError() == Error::DISCONNECTED, "old wait cannot consume new link");
        Require(
            client.WaitForNotificationAsync(0ms).get().Value().value_ == Bytes{3},
            "new link retains its own update");
        pendingOnShutdown = client.WaitForNotificationAsync(10s);
    }
    Require(pendingOnShutdown.wait_for(0ms) == std::future_status::ready, "shutdown wakes waits");
    Require(pendingOnShutdown.get().GetError() == Error::DISCONNECTED, "shutdown ends stream");
}

/**
 * @brief Checks that convenience discovery never picks an arbitrary device.
 */
void CheckServiceSelection() {
    Client     ambiguous(std::make_unique<TestBackend>(2));
    const auto matching = ambiguous.ScanForServiceAsync("180F").get();
    Require(matching && matching.Value().size() == 2, "filtered scan returns all matching devices");
    const auto noMatch = ambiguous.ScanForService("180D");
    Require(noMatch && noMatch.Value().empty(), "different service produces an empty scan");
    const auto result = ambiguous.ConnectToServiceAsync("180F").get();
    Require(result.GetError() == Error::AMBIGUOUS, "two matches require explicit selection");
    Require(
        result.Message() == "multiple Bluetooth devices advertise this service",
        "actionable ambiguity message");
    Require(
        ambiguous.Read("180F", "2A19").GetError() == Error::DISCONNECTED,
        "ambiguous scan never opens a link");
    Client noDevices(std::make_unique<TestBackend>(0));
    Require(noDevices.ConnectToService("180F").GetError() == Error::NOT_FOUND, "no match");
    Require(
        noDevices.ConnectToService("180F", 0ms).GetError() == Error::INVALID_ARGUMENT,
        "invalid duration rejected");
}

/**
 * @brief Exercises the one-UUID read, write and subscription shortcuts.
 */
void CheckSimpleCharacteristicCalls() {
    auto   implementation = std::make_unique<TestBackend>();
    auto&  backend        = *implementation;
    Client client(std::move(implementation));
    Require(client.Read("2A19").GetError() == Error::DISCONNECTED, "shortcut needs a connection");
    Require(
        client.ReadAsync("bad").get().GetError() == Error::INVALID_ARGUMENT,
        "shortcut validates UUID before discovery");
    Require(static_cast<bool>(client.ConnectToService("180F", 5ms)), "shortcut test connects");

    const auto battery = client.Read("2A19");
    Require(battery && battery.Value() == Bytes{84}, "shortcut reads the uniquely resolved value");
    const auto asyncBattery = client.ReadAsync(std::string(kBatteryLevel)).get();
    Require(asyncBattery && asyncBattery.Value() == Bytes{84}, "shortcut accepts a full UUID");
    Require(static_cast<bool>(client.Subscribe("2A19")), "shortcut subscribes");
    Require(static_cast<bool>(client.UnsubscribeAsync("2A19").get()), "shortcut unsubscribes");
    Require(static_cast<bool>(client.SubscribeAsync("2A19").get()), "async shortcut subscribes");
    Require(static_cast<bool>(client.Unsubscribe("2A19")), "sync shortcut unsubscribes");

    auto writing = client.WriteAsync(std::string("2A19"), {12}, WriteMode::WITHOUT_RESPONSE);
    backend.AllowWrite();
    Require(static_cast<bool>(writing.get()), "async literal bytes are owned by the queue");
    Require(
        static_cast<bool>(client.Write("2A19", {13})), "literal write defaults to acknowledgment");
    Require(static_cast<bool>(client.Write("2A19", Bytes{13})), "shortcut writes a byte buffer");
}

/**
 * @brief Rejects missing and duplicate characteristic UUIDs without choosing an arbitrary target.
 */
void CheckCharacteristicLookupErrors() {
    auto   implementation = std::make_unique<TestBackend>();
    auto&  backend        = *implementation;
    Client client(std::move(implementation));
    Require(static_cast<bool>(client.ConnectToService("180F", 5ms)), "lookup test connects");
    backend.AllowWrite();
    Require(
        client.Read("FFF0").GetError() == Error::NOT_FOUND, "missing characteristic is explicit");

    const Characteristic level{.uuid_ = std::string(kBatteryLevel)};
    backend.SetServices(std::vector<Service>{
        {          std::string(kBatteryService), {level}},
        {"0000180a-0000-1000-8000-00805f9b34fb", {level}},
    });
    Require(
        client.ReadAsync("2A19").get().GetError() == Error::AMBIGUOUS_CHARACTERISTIC,
        "ambiguous read does not choose a service");
    Require(
        client.Write("2A19", {13}).GetError() == Error::AMBIGUOUS_CHARACTERISTIC,
        "ambiguous write does not reach the transport");
    Require(
        client.Subscribe("2A19").GetError() == Error::AMBIGUOUS_CHARACTERISTIC,
        "ambiguous subscription does not choose a service");
    Require(
        static_cast<bool>(client.Read("180F", "2A19")), "explicit service still selects a target");

    backend.SetServices(std::vector<Service>{
        {std::string(kBatteryService), {level, level}}
    });
    Require(
        client.Read("2A19").GetError() == Error::AMBIGUOUS_CHARACTERISTIC,
        "duplicate attributes in one service are rejected by the shortcut");
    backend.SetServices(Error::PERMISSION_DENIED);
    Require(
        client.Read("2A19").GetError() == Error::PERMISSION_DENIED,
        "shortcut forwards the discovery error");
    Require(
        static_cast<bool>(client.Read("180F", "2A19")),
        "explicit UUID pair bypasses service discovery");
    Require(
        client.Read("", "2A19").GetError() == Error::INVALID_ARGUMENT,
        "empty explicit service does not select automatic lookup");
}

/**
 * @brief Checks that incomplete or invalid application-host replies become portable errors.
 */
void CheckHostReplies() {
    namespace Detail     = XOS::Bluetooth::Detail;
    const auto poweredOn = Detail::DecodeHostStatus(Bytes{1, 3, 1});
    Require(poweredOn && poweredOn.Value().power_ == Power::ON, "host status payload");
    Require(
        Detail::DecodeHostStatus(Bytes{1, 200, 1}).GetError() == Error::SYSTEM_ERROR,
        "invalid host enum becomes a result error");
    Require(
        Detail::DecodeHostDevices(Bytes{0, 0, 0, 1}).GetError() == Error::SYSTEM_ERROR,
        "truncated host scan becomes a result error");
    Require(Detail::DecodeHostServices(Bytes{0, 0, 0, 0}).Value().empty(), "empty host GATT tree");
    const auto value = Detail::DecodeHostValue(Bytes{0, 0, 0, 1, 42});
    Require(value && value.Value() == Bytes{42}, "length-prefixed GATT value");
    Require(
        Detail::DecodeHostValue(Error::HOST_NOT_READY).GetError() == Error::HOST_NOT_READY,
        "missing host is reported directly");
}

}  // namespace
#endif

/**
 * @brief Runs the hardware-independent Bluetooth regression tests.
 * @return Zero if every assertion passes.
 */
int main() {
#if !defined(XOS_BLUETOOTH_NO_THREADS)
    Require(ErrorMessage(Error::TIMEOUT) == "Bluetooth operation timed out", "portable error text");
    CheckSession();
    CheckFutureLifetime();
    CheckCommandQueue();
    CheckNotificationWaits();
    CheckServiceSelection();
    CheckSimpleCharacteristicCalls();
    CheckCharacteristicLookupErrors();
    CheckHostReplies();
#if defined(_WIN32)
    if (IsCurrentSystemSupported() == XOS::SystemSupport::SUPPORTED) {
        // Exercise the native worker and MTA without scanning or touching a peripheral.
        Client native;
        Require(native.Connect(Device{.id_ = "not-scanned"}).GetError() == Error::NOT_FOUND,
                "Windows must reject an unknown device ID");
        Require(native.GetServicesAsync().get().GetError() == Error::DISCONNECTED,
                "Windows service discovery requires a connection");
        Require(native.WaitForNotificationAsync(100ms).get().GetError() == Error::DISCONNECTED,
                "failed Windows connect must leave notifications disconnected");
        Require(native.Disconnect() && native.DisconnectAsync().get(),
                "Windows disconnect is idempotent");
    }
#endif
#endif
#if defined(XOS_BLUETOOTH_EXPECT_STATUS_ONLY)
    Require(IsCurrentSystemSupported() == XOS::SystemSupport::PARTIALLY_SUPPORTED, "status only");
    Client statusOnly;
    CheckUnsupported(statusOnly.Scan(), "status-only scan");
    CheckUnsupported(statusOnly.WaitForNotification(), "status-only wait");
    CheckUnsupported(statusOnly.WaitForNotificationAsync(), "status-only async wait");
#elif defined(XOS_BLUETOOTH_EXPECT_SUPPORTED)
    Require(IsCurrentSystemSupported() == XOS::SystemSupport::SUPPORTED, "native backend");
#elif defined(XOS_BLUETOOTH_EXPECT_UNSUPPORTED) || defined(XOS_BLUETOOTH_NO_THREADS)
    CheckUnsupportedClient();
#else
    if (XOS::Bluetooth::IsCurrentSystemSupported() == XOS::SystemSupport::UNSUPPORTED) {
        CheckUnsupportedClient();
    }
#endif
    return 0;
}
