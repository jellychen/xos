/**
 * @file windows-backend.cc
 * @brief Implements the Windows Bluetooth LE backend with C++/WinRT.
 */

#include "../native.h"

#include "../notification-queue.h"
#include "../uuid.h"
#include "common/functional/scope-exit.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <future>
#include <map>
#include <mutex>
#include <thread>

#include <objbase.h>
#include <winrt/Windows.Devices.Bluetooth.Advertisement.h>
#include <winrt/Windows.Devices.Bluetooth.GenericAttributeProfile.h>
#include <winrt/Windows.Devices.Radios.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.Metadata.h>
#include <winrt/Windows.Storage.Streams.h>

namespace XOS::Bluetooth::Detail {
namespace {

using namespace winrt::Windows::Devices::Bluetooth;
using namespace winrt::Windows::Devices::Bluetooth::Advertisement;
using namespace winrt::Windows::Devices::Bluetooth::GenericAttributeProfile;
using namespace winrt::Windows::Devices::Radios;
using namespace winrt::Windows::Foundation;
using namespace winrt::Windows::Storage::Streams;

/**
 * @brief Holds the advertisement watcher results while its callbacks can still be active.
 */
struct ScanState {
    /**
     * @brief Protects advertised devices and the watcher termination status.
     */
    std::mutex mutex_;
    /**
     * @brief Wakes the scanning caller when the watcher stops early.
     */
    std::condition_variable changed_;
    /**
     * @brief Devices and their Windows address types indexed by scan ID.
     */
    std::map<std::string, std::pair<Device, BluetoothAddressType>> devices_;
    /**
     * @brief Failure reported by the watcher, if it was stopped by the OS.
     */
    std::optional<Error> error_;
};

/**
 * @brief Bounds waits for individual native async operations.
 */
constexpr auto kTimeout = std::chrono::seconds(10);

/**
 * @brief Maps WinRT Bluetooth error statuses to public result codes.
 * @param error Native Bluetooth error.
 * @return Portable failure or NONE.
 */
Error Translate(BluetoothError error) {
    switch (error) {
    case BluetoothError::Success:               return Error::NONE;
    case BluetoothError::RadioNotAvailable:     return Error::NO_ADAPTER;
    case BluetoothError::DeviceNotConnected:    return Error::DISCONNECTED;
    case BluetoothError::DisabledByPolicy:
    case BluetoothError::ConsentRequired:       return Error::PERMISSION_DENIED;
    case BluetoothError::DisabledByUser:        return Error::POWERED_OFF;
    case BluetoothError::NotSupported:
    case BluetoothError::TransportNotSupported: return Error::UNSUPPORTED;
    case BluetoothError::ResourceInUse:         return Error::BUSY;
    default:                                    return Error::SYSTEM_ERROR;
    }
}

/**
 * @brief Maps status codes returned by remote GATT operations.
 * @param status Native completion status.
 * @return Action result.
 */
Action CheckGatt(GattCommunicationStatus status) {
    switch (status) {
    case GattCommunicationStatus::Success:       return std::monostate{};
    case GattCommunicationStatus::Unreachable:   return Error::DISCONNECTED;
    case GattCommunicationStatus::AccessDenied:  return Error::PERMISSION_DENIED;
    case GattCommunicationStatus::ProtocolError: return Error::DEVICE_REJECTED;
    }
    return Error::SYSTEM_ERROR;
}

/**
 * @brief Calls WinRT from an MTA, including when invoked by a single-threaded UI application.
 * @tparam F Callable returning a Bluetooth result.
 * @param operation Action to run in an initialized apartment.
 * @return Action result or an HRESULT mapped to a portable error.
 */
template <typename F>
auto OnMta(F&& operation) -> std::invoke_result_t<F> {
    using Output = std::invoke_result_t<F>;
    auto run     = [&]() -> Output {
        const HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(initialized)) {
            return Error::SYSTEM_ERROR;
        }
        const Common::ScopeExit apartment([]() noexcept { CoUninitialize(); });
        try {
            return operation();
        } catch (const winrt::hresult_access_denied&) {
            return Error::PERMISSION_DENIED;
        } catch (const winrt::hresult_not_implemented&) {
            return Error::UNSUPPORTED;
        } catch (const winrt::hresult_error& error) {
            if (error.code() == E_NOINTERFACE || error.code() == REGDB_E_CLASSNOTREG) {
                return Error::UNSUPPORTED;
            }
            return error.code() == HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED)
                           ? Error::DISCONNECTED
                           : Error::SYSTEM_ERROR;
        }
    };
    APTTYPE          type;
    APTTYPEQUALIFIER qualifier;
    if (SUCCEEDED(CoGetApartmentType(&type, &qualifier)) && type != APTTYPE_MTA) {
        return std::async(std::launch::async, run).get();
    }
    return run();
}

/**
 * @brief Reads address type only when both the SDK and Windows runtime expose it.
 * @tparam Event Advertisement event type projected by the installed Windows SDK.
 * @param event Received Bluetooth advertisement.
 * @param hasAddressType Whether the runtime supports the optional property.
 * @return Reported type or Unspecified on older Windows releases.
 */
template <typename Event>
BluetoothAddressType AdvertisementAddressType(const Event& event, bool hasAddressType) {
    if constexpr (requires { event.BluetoothAddressType(); }) {
        if (hasAddressType) {
            return event.BluetoothAddressType();
        }
    }
    return BluetoothAddressType::Unspecified;
}

/**
 * @brief Waits on a WinRT async operation outside the UI apartment.
 * @tparam T Native result type of the operation.
 * @param operation Awaitable supplied by Windows.
 * @return Native result or timeout. Other native errors propagate to OnMta.
 */
template <typename T>
Result<T> Await(const IAsyncOperation<T>& operation) {
    if (operation.wait_for(kTimeout) == AsyncStatus::Started) {
        operation.Cancel();
        return Error::TIMEOUT;
    }
    try {
        return operation.GetResults();
    } catch (const winrt::hresult_access_denied&) {
        return Error::PERMISSION_DENIED;
    }
}

/**
 * @brief Formats a WinRT GUID as a lowercase canonical characteristic or service UUID.
 * @param uuid Native UUID value.
 * @return Canonical UUID string.
 */
std::string Uuid(const winrt::guid& uuid) {
    const auto value = winrt::to_string(winrt::to_hstring(uuid));
    return NormalizeUuid(std::string_view(value).substr(1, 36));
}

/**
 * @brief Copies a WinRT buffer into a byte vector owned by the caller.
 * @param value Native buffer retained for this call.
 * @return Characteristic payload.
 */
Bytes ReadBuffer(const IBuffer& value) {
    if (!value || !value.Length()) {
        return {};
    }
    Bytes bytes(value.Length());
    DataReader::FromBuffer(value).ReadBytes(bytes);
    return bytes;
}

/**
 * @brief Implements scan and one active GATT session using native Windows objects.
 */
class WindowsBackend final : public Backend {
public:

    /**
     * @brief Releases handlers and all device objects before the client is destroyed.
     */
    ~WindowsBackend() override {
        try {
            (void)Disconnect();
        } catch (...) {
            ReportDisconnected();
        }
    }

    /**
     * @brief Reads the Windows default BLE adapter and its radio state.
     * @return Adapter snapshot or a system error.
     */
    Result<AdapterStatus> GetStatus() override {
        return OnMta([]() -> Result<AdapterStatus> {
            const auto adapter = Await(BluetoothAdapter::GetDefaultAsync());
            if (!adapter) {
                return adapter.GetError();
            }
            if (!adapter.Value() || !adapter.Value().IsLowEnergySupported() ||
                !adapter.Value().IsCentralRoleSupported()) {
                return AdapterStatus{.presence_ = Presence::ABSENT};
            }
            const auto radio = Await(adapter.Value().GetRadioAsync());
            if (!radio) {
                return radio.GetError() == Error::PERMISSION_DENIED
                           ? Result<AdapterStatus>(
                                 {.presence_ = Presence::PRESENT, .access_ = Access::DENIED})
                           : Result<AdapterStatus>(radio.GetError());
            }
            AdapterStatus status{.presence_ = Presence::PRESENT};
            if (radio.Value()) {
                switch (radio.Value().State()) {
                case RadioState::On:       status.power_ = Power::ON; break;
                case RadioState::Off:      status.power_ = Power::OFF; break;
                case RadioState::Disabled: status.power_ = Power::DISABLED; break;
                default:                   break;
                }
            }
            return status;
        });
    }

    /**
     * @brief Captures unique advertisement sources during the scan window.
     * @param duration Requested scan duration in milliseconds.
     * @return Recent scan results or a watcher error.
     */
    Result<std::vector<Device>> Scan(std::chrono::milliseconds duration) override {
        return OnMta([&]() -> Result<std::vector<Device>> {
            const auto                      state = std::make_shared<ScanState>();
            BluetoothLEAdvertisementWatcher watcher;
            watcher.ScanningMode(BluetoothLEScanningMode::Active);
            const bool hasAddressType = Metadata::ApiInformation::IsPropertyPresent(
                L"Windows.Devices.Bluetooth.Advertisement."
                L"BluetoothLEAdvertisementReceivedEventArgs",
                L"BluetoothAddressType");
            const auto received = watcher.Received(
                winrt::auto_revoke, [state, hasAddressType](auto&&, const auto& event) {
                    try {
                        const auto type = AdvertisementAddressType(event, hasAddressType);
                        const auto id   = std::to_string(event.BluetoothAddress()) + ":" +
                                        std::to_string(static_cast<int>(type));
                        const std::lock_guard lock(state->mutex_);
                        auto& [device, addressType] = state->devices_[id];
                        addressType                 = type;
                        device.id_                  = id;
                        device.rssi_                = event.RawSignalStrengthInDBm();
                        const auto advertisement    = event.Advertisement();
                        if (!advertisement.LocalName().empty()) {
                            device.name_ = winrt::to_string(advertisement.LocalName());
                        }
                        for (const auto& uuid : advertisement.ServiceUuids()) {
                            auto value = Uuid(uuid);
                            if (std::find(
                                    device.advertised_services_.begin(),
                                    device.advertised_services_.end(),
                                    value) == device.advertised_services_.end()) {
                                device.advertised_services_.push_back(std::move(value));
                            }
                        }
                    } catch (...) {
                        // WinRT invokes this delegate on its own callback thread.
                    }
                });
            const auto stopped =
                watcher.Stopped(winrt::auto_revoke, [state](auto&&, const auto& event) {
                    const std::lock_guard lock(state->mutex_);
                    state->error_ = Translate(event.Error());
                    state->changed_.notify_one();
                });
            watcher.Start();
            std::unique_lock lock(state->mutex_);
            state->changed_.wait_for(lock, duration, [&] { return state->error_.has_value(); });
            const auto error = state->error_.value_or(Error::NONE);
            lock.unlock();
            watcher.Stop();
            lock.lock();
            if (error != Error::NONE) {
                return error;
            }
            scanned_.clear();
            std::vector<Device> devices;
            for (auto& [id, item] : state->devices_) {
                const auto end = id.find(':');
                scanned_.emplace(id, std::pair{std::stoull(id.substr(0, end)), item.second});
                devices.push_back(std::move(item.first));
            }
            return devices;
        });
    }

    /**
     * @brief Retains the scanned Windows device and opens its remote GATT database.
     * @param deviceId Identifier issued by the last scan.
     * @return Connection result.
     */
    Action Connect(const std::string& deviceId) override {
        return OnMta([&]() -> Action {
            if (peer_ && alive_ && *alive_) {
                return peer_id_ == deviceId ? Action(std::monostate{}) : Action(Error::BUSY);
            }
            const auto known = scanned_.find(deviceId);
            if (known == scanned_.end()) {
                return Error::NOT_FOUND;
            }
            Close();
            const auto [address, type] = known->second;
            auto peer                  = Await(
                type == BluetoothAddressType::Unspecified
                    ? BluetoothLEDevice::FromBluetoothAddressAsync(address)
                    : BluetoothLEDevice::FromBluetoothAddressAsync(address, type));
            if (!peer || !peer.Value()) {
                return peer ? Error::NOT_FOUND : peer.GetError();
            }
            peer_ = std::move(peer).Value();
            // A failed discovery or event registration must not leave a live session.
            Common::ScopeExit rollback([this]() noexcept {
                try {
                    Close();
                } catch (...) {
                    // Preserve the original connection failure.
                }
            });
            const auto gatt = Await(peer_.GetGattServicesAsync(BluetoothCacheMode::Uncached));
            if (!gatt) {
                return gatt.GetError();
            }
            auto checked = CheckGatt(gatt.Value().Status());
            if (!checked) {
                return checked;
            }
            for (const auto& service : gatt.Value().Services()) {
                services_.push_back(service);
            }
            peer_id_        = deviceId;
            alive_          = std::make_shared<std::atomic_bool>(true);
            const auto sink = NotificationSink();
            generation_     = sink->Begin();
            disconnected_   = peer_.ConnectionStatusChanged(
                winrt::auto_revoke,
                [sink, alive = alive_, generation = generation_](
                    const BluetoothLEDevice& device, auto&&) {
                    try {
                        if (device.ConnectionStatus() == BluetoothConnectionStatus::Disconnected &&
                            alive->exchange(false)) {
                            sink->End(generation);
                        }
                    } catch (const winrt::hresult_error&) {
                        if (alive->exchange(false)) {
                            sink->End(generation);
                        }
                    }
                });
            if (peer_.ConnectionStatus() != BluetoothConnectionStatus::Connected || !*alive_) {
                return Error::DISCONNECTED;
            }
            rollback.Release();
            return std::monostate{};
        });
    }

    /**
     * @brief Releases the Windows GATT connection and stops local notification delivery.
     * @return Local teardown status.
     */
    Action Disconnect() override {
        return OnMta([&]() -> Action {
            Close();
            return std::monostate{};
        });
    }

    /**
     * @brief Enumerates the characteristics of each remote service.
     * @return Discovered GATT tree, or an error from Windows.
     */
    Result<std::vector<Service>> GetServices() override {
        return OnMta([&]() -> Result<std::vector<Service>> {
            if (!alive_ || !*alive_) {
                return Error::DISCONNECTED;
            }
            std::vector<Service> discovered;
            for (const auto& service : services_) {
                auto attributes = Await(service.GetCharacteristicsAsync());
                if (!attributes) {
                    return attributes.GetError();
                }
                const auto status = CheckGatt(attributes.Value().Status());
                if (!status) {
                    return status.GetError();
                }
                Service item{.uuid_ = Uuid(service.Uuid()), .characteristics_ = {}};
                for (const auto& attribute : attributes.Value().Characteristics()) {
                    const auto flags = attribute.CharacteristicProperties();
                    const auto has   = [flags](GattCharacteristicProperties property) {
                        return (flags & property) == property;
                    };
                    item.characteristics_.push_back({
                        .uuid_      = Uuid(attribute.Uuid()),
                        .can_read_  = has(GattCharacteristicProperties::Read),
                        .can_write_ = has(GattCharacteristicProperties::Write),
                        .can_write_without_response_ =
                            has(GattCharacteristicProperties::WriteWithoutResponse),
                        .can_notify_   = has(GattCharacteristicProperties::Notify),
                        .can_indicate_ = has(GattCharacteristicProperties::Indicate),
                    });
                }
                discovered.push_back(std::move(item));
            }
            return discovered;
        });
    }

    /**
     * @brief Reads a characteristic value directly from the device.
     * @param serviceUuid Canonical service UUID.
     * @param characteristicUuid Canonical characteristic UUID.
     * @return Owned bytes or an error from the read.
     */
    Result<Bytes> Read(std::string_view serviceUuid, std::string_view characteristicUuid) override {
        return OnMta([&]() -> Result<Bytes> {
            const auto attribute = Find(serviceUuid, characteristicUuid);
            if (!attribute) {
                return attribute.GetError();
            }
            const auto value =
                Await(attribute.Value().ReadValueAsync(BluetoothCacheMode::Uncached));
            if (!value) {
                return value.GetError();
            }
            const auto status = CheckGatt(value.Value().Status());
            return status ? Result<Bytes>(ReadBuffer(value.Value().Value())) : status.GetError();
        });
    }

    /**
     * @brief Sends an acknowledged or unacknowledged Windows GATT write.
     * @param serviceUuid Canonical service UUID.
     * @param characteristicUuid Canonical characteristic UUID.
     * @param value Borrowed data bytes.
     * @param mode Write acknowledgment mode.
     * @return Write result.
     */
    Action Write(
        std::string_view              serviceUuid,
        std::string_view              characteristicUuid,
        std::span<const std::uint8_t> value,
        WriteMode                     mode) override {
        return OnMta([&]() -> Action {
            const auto attribute = Find(serviceUuid, characteristicUuid);
            if (!attribute) {
                return attribute.GetError();
            }
            DataWriter writer;
            if (!value.empty()) {
                writer.WriteBytes(winrt::array_view<const std::uint8_t>(
                    value.data(), value.data() + value.size()));
            }
            const auto option = mode == WriteMode::WITH_RESPONSE
                                    ? GattWriteOption::WriteWithResponse
                                    : GattWriteOption::WriteWithoutResponse;
            const auto result =
                Await(attribute.Value().WriteValueAsync(writer.DetachBuffer(), option));
            return result ? CheckGatt(result.Value()) : Action(result.GetError());
        });
    }

    /**
     * @brief Configures the CCCD and manages the matching native notification handler.
     * @param serviceUuid Canonical service UUID.
     * @param characteristicUuid Canonical characteristic UUID.
     * @param enabled Desired update state.
     * @return Status of the native subscription request.
     */
    Action SetNotifications(
        std::string_view serviceUuid,
        std::string_view characteristicUuid,
        bool             enabled) override {
        return OnMta([&]() -> Action {
            if (!alive_ || !*alive_) {
                return Error::DISCONNECTED;
            }
            const auto key   = std::pair{std::string(serviceUuid), std::string(characteristicUuid)};
            const auto found = subscriptions_.find(key);
            if ((found != subscriptions_.end()) == enabled) {
                return std::monostate{};
            }
            // Disable the exact characteristic that owns the event handler.
            const auto attribute = enabled ? Find(serviceUuid, characteristicUuid)
                                           : Result<GattCharacteristic>(found->second.first);
            if (!attribute) {
                return attribute.GetError();
            }
            auto config = GattClientCharacteristicConfigurationDescriptorValue::None;
            GattCharacteristic::ValueChanged_revoker handler;
            if (enabled) {
                const auto flags = attribute.Value().CharacteristicProperties();
                if ((flags & GattCharacteristicProperties::Notify) ==
                    GattCharacteristicProperties::Notify) {
                    config = GattClientCharacteristicConfigurationDescriptorValue::Notify;
                } else if (
                    (flags & GattCharacteristicProperties::Indicate) ==
                    GattCharacteristicProperties::Indicate) {
                    config = GattClientCharacteristicConfigurationDescriptorValue::Indicate;
                } else {
                    return Error::UNSUPPORTED;
                }
                const auto sink = NotificationSink();
                handler         = attribute.Value().ValueChanged(
                    winrt::auto_revoke,
                    [sink, key, alive = alive_, generation = generation_](
                        auto&&, const auto& update) {
                        try {
                            if (*alive) {
                                sink->Push(
                                    {key.first,
                                     key.second,
                                     ReadBuffer(update.CharacteristicValue())},
                                    generation);
                            }
                        } catch (...) {
                            // Do not transfer a C++ exception to the WinRT event source.
                        }
                    });
            }
            const auto configured = Await(
                attribute.Value().WriteClientCharacteristicConfigurationDescriptorAsync(config));
            if (!configured) {
                return configured.GetError();
            }
            const auto status = CheckGatt(configured.Value());
            if (!status) {
                return status;
            }
            if (enabled) {
                subscriptions_.emplace(key, std::pair{attribute.Value(), std::move(handler)});
            } else {
                subscriptions_.erase(found);
            }
            return std::monostate{};
        });
    }

private:

    /**
     * @brief Invalidates this client and closes native objects from the current MTA.
     */
    void Close() {
        if (alive_) {
            *alive_ = false;
        }
        ReportDisconnected();
        subscriptions_.clear();
        disconnected_.revoke();
        // Clear the session even if a native Close call throws.
        auto peer = std::exchange(peer_, nullptr);
        auto services = std::exchange(services_, {});
        peer_id_.clear();
        for (const auto& service : services) {
            service.Close();
        }
        if (peer) {
            peer.Close();
        }
    }

    /**
     * @brief Looks up an attribute on the active remote device by its UUID pair.
     * @param serviceUuid Canonical containing service UUID.
     * @param characteristicUuid Canonical characteristic UUID.
     * @return Owned WinRT attribute reference or a lookup error.
     */
    Result<GattCharacteristic> Find(
        std::string_view serviceUuid,
        std::string_view characteristicUuid) {
        if (!alive_ || !*alive_) {
            return Error::DISCONNECTED;
        }
        for (const auto& service : services_) {
            if (Uuid(service.Uuid()) != serviceUuid) {
                continue;
            }
            const auto attributes = Await(service.GetCharacteristicsAsync());
            if (!attributes) {
                return attributes.GetError();
            }
            const auto status = CheckGatt(attributes.Value().Status());
            if (!status) {
                return status.GetError();
            }
            for (const auto& attribute : attributes.Value().Characteristics()) {
                if (Uuid(attribute.Uuid()) == characteristicUuid) {
                    return attribute;
                }
            }
        }
        return Error::NOT_FOUND;
    }

    /**
     * @brief Resolves opaque scan IDs to native addresses and address types.
     */
    std::map<std::string, std::pair<std::uint64_t, BluetoothAddressType>> scanned_;
    /**
     * @brief Active Windows device reference and its corresponding scan ID.
     */
    BluetoothLEDevice peer_{nullptr};
    std::string       peer_id_;
    /**
     * @brief Retained GATT service references keeping the Windows link open.
     */
    std::vector<GattDeviceService> services_;
    /**
     * @brief Shared connection flag used by the device and characteristic callbacks.
     */
    std::shared_ptr<std::atomic_bool> alive_;
    /**
     * @brief Queue generation captured by handlers for this connection.
     */
    std::uint64_t generation_ = 0;
    /**
     * @brief Automatically removed handler that observes disconnects.
     */
    BluetoothLEDevice::ConnectionStatusChanged_revoker disconnected_;
    /**
     * @brief Notification handlers indexed by canonical service and characteristic UUID.
     */
    std::map<
        std::pair<std::string, std::string>,
        std::pair<GattCharacteristic, GattCharacteristic::ValueChanged_revoker>>
        subscriptions_;
};

}  // namespace

/**
 * @brief Creates the Windows GATT central backend.
 * @return An owned Windows BLE client transport.
 */
std::unique_ptr<Backend> CreateNativeBackend() {
    return std::make_unique<WindowsBackend>();
}

}  // namespace XOS::Bluetooth::Detail
