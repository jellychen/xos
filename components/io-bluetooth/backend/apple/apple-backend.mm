/**
 * @file apple-backend.mm
 * @brief Implements Bluetooth LE central operations with CoreBluetooth.
 */

#include "../native.h"

#include "../notification-queue.h"
#include "../uuid.h"

#include <algorithm>
#include <map>

#import <CoreBluetooth/CoreBluetooth.h>
#import <Foundation/Foundation.h>
#import <dispatch/dispatch.h>

namespace XOS::Bluetooth::Detail {

/**
 * @brief Identifies the native callback expected by the pending operation.
 */
enum class AppleOperation {
    /**
     * @brief No callback is pending.
     */
    IDLE,
    /**
     * @brief Waits for the Bluetooth manager to publish its state.
     */
    STATUS,
    /**
     * @brief Waits for scan completion or adapter loss.
     */
    SCAN,
    /**
     * @brief Waits for a connection result.
     */
    CONNECT,
    /**
     * @brief Waits for link teardown.
     */
    DISCONNECT,
    /**
     * @brief Waits for services and characteristics.
     */
    SERVICES,
    /**
     * @brief Waits for a characteristic value.
     */
    READ,
    /**
     * @brief Waits for a write response.
     */
    WRITE,
    /**
     * @brief Waits for room to send an unacknowledged write.
     */
    WRITE_READY,
    /**
     * @brief Waits for the subscription state to change.
     */
    NOTIFY,
};

}  // namespace XOS::Bluetooth::Detail

using namespace XOS::Bluetooth;
using namespace XOS::Bluetooth::Detail;

/**
 * @brief Holds CoreBluetooth state and receives events exclusively on a serial dispatch queue.
 */
@interface NXRBluetoothDelegate : NSObject <CBCentralManagerDelegate, CBPeripheralDelegate> {
@public
    /**
     * @brief Bluetooth controller, scanned references, active peer and pending GATT attribute.
     */
    CBCentralManager*                              manager_;
    NSMutableDictionary<NSString*, CBPeripheral*>* peripherals_;
    CBPeripheral*                                  peer_;
    CBCharacteristic*                              attribute_;
    /**
     * @brief Updates are forwarded to this queue independently of the client lock.
     */
    std::shared_ptr<NotificationQueue> notifications_;
    /**
     * @brief Scan results indexed by stable CoreBluetooth UUID for the current scan.
     */
    std::map<std::string, Device> devices_;
    /**
     * @brief The per-operation semaphore, matching operation tag and completion result.
     */
    dispatch_semaphore_t completed_;
    AppleOperation       pending_;
    Error                error_;
    /**
     * @brief Value returned by the current read operation.
     */
    Bytes value_;
    /**
     * @brief Number of service discovery callbacks still expected.
     */
    NSUInteger remaining_services_;
    /**
     * @brief Whether the cached service graph can be used without rediscovery.
     */
    bool services_ready_;
    /**
     * @brief Whether the old link is closing and cannot accept new GATT operations.
     */
    bool closing_;
}

/**
 * @brief Resolves the in-flight request if its callback matches.
 * @param operation Callback operation tag.
 * @param error Outcome of the request.
 */
- (void)Complete:(AppleOperation)operation error:(Error)error;

/**
 * @brief Cancels the active peer and invalidates its GATT state.
 */
- (void)ClosePeer;

@end

namespace {

/**
 * @brief Converts a retained platform string into an owned UTF-8 string.
 * @param value Apple string, which may be nil.
 * @return An owned UTF-8 string or empty when no string exists.
 */
std::string Text(NSString* value) {
    const char* utf8 = value.UTF8String;
    return utf8 ? utf8 : "";
}

/**
 * @brief Checks the Bluetooth authorization independently of controller state.
 * @return Authorization reported by CoreBluetooth.
 */
Access Authorization() {
    switch (CBManager.authorization) {
    case CBManagerAuthorizationAllowedAlways: return Access::ALLOWED;
    case CBManagerAuthorizationDenied:
    case CBManagerAuthorizationRestricted:    return Access::DENIED;
    case CBManagerAuthorizationNotDetermined: return Access::UNKNOWN;
    }
    return Access::UNKNOWN;
}

/**
 * @brief Translates platform adapter state and authorization into a snapshot.
 * @param state Current CoreBluetooth controller state.
 * @return Adapter state with independently observed fields.
 */
AdapterStatus Status(CBManagerState state) {
    AdapterStatus status;
    status.access_ = Authorization();
    switch (state) {
    case CBManagerStatePoweredOn:
        status.presence_ = Presence::PRESENT;
        status.power_    = Power::ON;
        break;
    case CBManagerStatePoweredOff:
        status.presence_ = Presence::PRESENT;
        status.power_    = Power::OFF;
        break;
    case CBManagerStateUnsupported:
        // The OS can withhold BLE on a device even if other Bluetooth functionality exists.
        status.presence_ = Presence::ABSENT;
        break;
    case CBManagerStateUnauthorized: status.access_ = Access::DENIED; break;
    default:                         break;
    }
    return status;
}

/**
 * @brief Maps a controller state to the error for an operation that needs Bluetooth on.
 * @param state Current CoreBluetooth controller state.
 * @return NONE when Bluetooth is ready, otherwise a specific failure.
 */
Error CheckRadio(CBManagerState state) {
    switch (state) {
    case CBManagerStatePoweredOn:    return Error::NONE;
    case CBManagerStatePoweredOff:   return Error::POWERED_OFF;
    case CBManagerStateUnauthorized: return Error::PERMISSION_DENIED;
    case CBManagerStateUnsupported:  return Error::NO_ADAPTER;
    default:                         return Error::SYSTEM_ERROR;
    }
}

/**
 * @brief Maps CoreBluetooth connection and ATT errors without losing actionable failures.
 * @param error Error provided by CoreBluetooth, or nil on success.
 * @return Portable Bluetooth result code.
 */
Error Translate(NSError* error) {
    if (!error) {
        return Error::NONE;
    }
    if ([error.domain isEqualToString:CBATTErrorDomain]) {
        switch (error.code) {
        case CBATTErrorInsufficientAuthentication:
        case CBATTErrorInsufficientAuthorization:
        case CBATTErrorInsufficientEncryption:     return Error::PERMISSION_DENIED;
        default:                                   return Error::DEVICE_REJECTED;
        }
    }
    if ([error.domain isEqualToString:CBErrorDomain]) {
        switch (error.code) {
        case CBErrorConnectionTimeout:      return Error::TIMEOUT;
        case CBErrorPeripheralDisconnected:
        case CBErrorNotConnected:           return Error::DISCONNECTED;
        case CBErrorUnknownDevice:          return Error::NOT_FOUND;
        case CBErrorOperationNotSupported:  return Error::UNSUPPORTED;
        default:                            break;
        }
    }
    return Error::SYSTEM_ERROR;
}

/**
 * @brief Copies a characteristic value into a standard byte vector.
 * @param data Value from CoreBluetooth, possibly empty.
 * @return Owned value bytes.
 */
Bytes CopyBytes(NSData* data) {
    if (data.length == 0) {
        return {};
    }
    const auto* begin = static_cast<const std::uint8_t*>(data.bytes);
    return Bytes(begin, begin + data.length);
}

}  // namespace

@implementation NXRBluetoothDelegate

/**
 * @brief Signals the waiting worker once for the matching native request.
 * @param operation Callback operation tag.
 * @param error Status to give the waiting worker.
 */
- (void)Complete:(AppleOperation)operation error:(Error)error {
    if (pending_ != operation || operation == AppleOperation::IDLE) {
        return;
    }
    pending_ = AppleOperation::IDLE;
    error_   = error;
    dispatch_semaphore_signal(completed_);
}

/**
 * @brief Stops using the active link and asks the OS to tear it down.
 */
- (void)ClosePeer {
    services_ready_ = false;
    attribute_      = nil;
    notifications_->End();
    if (!peer_ || closing_) {
        return;
    }
    if (peer_.state == CBPeripheralStateDisconnected) {
        peer_.delegate = nil;
        peer_          = nil;
        return;
    }
    // Keep this peer until its terminal callback so a late result cannot finish a new request.
    closing_ = true;
    [manager_ cancelPeripheralConnection:peer_];
}

/**
 * @brief Updates or invalidates the active operation when the radio changes.
 * @param central Controller reporting its new state.
 */
- (void)centralManagerDidUpdateState:(CBCentralManager*)central {
    if (pending_ == AppleOperation::STATUS) {
        if (central.state == CBManagerStateUnknown || central.state == CBManagerStateResetting) {
            return;
        }
        [self Complete:AppleOperation::STATUS error:Error::NONE];
    }
    if (central.state != CBManagerStatePoweredOn) {
        [self Complete:pending_ error:CheckRadio(central.state)];
        [self ClosePeer];
        // CoreBluetooth invalidates peer objects when the radio becomes unavailable.
        peer_.delegate = nil;
        peer_          = nil;
        closing_       = false;
        [peripherals_ removeAllObjects];
    }
}

/**
 * @brief Records an advertisement observed inside the current scan window.
 * @param central Controller that observed the peer.
 * @param peripheral Discovered device.
 * @param advertisementData Available advertising fields.
 * @param RSSI Signal strength or Apple's unknown sentinel.
 */
- (void)centralManager:(CBCentralManager*)central
    didDiscoverPeripheral:(CBPeripheral*)peripheral
        advertisementData:(NSDictionary<NSString*, id>*)advertisementData
                     RSSI:(NSNumber*)RSSI {
    if (central != manager_ || pending_ != AppleOperation::SCAN) {
        return;
    }
    NSString* key    = peripheral.identifier.UUIDString;
    auto&     device = devices_[Text(key)];
    device.id_       = Text(key);
    NSString* name   = advertisementData[CBAdvertisementDataLocalNameKey];
    if (name.length || device.name_.empty()) {
        device.name_ = Text(name.length ? name : peripheral.name);
    }
    if (RSSI && RSSI.intValue != 127) {
        device.rssi_ = RSSI.intValue;
    }
    for (CBUUID* uuid in advertisementData[CBAdvertisementDataServiceUUIDsKey]) {
        auto service = NormalizeUuid(Text(uuid.UUIDString));
        if (std::find(
                device.advertised_services_.begin(), device.advertised_services_.end(), service) ==
            device.advertised_services_.end()) {
            device.advertised_services_.push_back(std::move(service));
        }
    }
    peripherals_[key] = peripheral;
}

/**
 * @brief Makes a newly connected peripheral available for GATT operations.
 * @param central Controller that established the link.
 * @param peripheral Device that connected.
 */
- (void)centralManager:(CBCentralManager*)central didConnectPeripheral:(CBPeripheral*)peripheral {
    if (central == manager_ && peripheral == peer_ && !closing_) {
        notifications_->Begin();
        [self Complete:AppleOperation::CONNECT error:Error::NONE];
    }
}

/**
 * @brief Cleans up a connection attempt that the OS rejected.
 * @param central Controller that attempted the link.
 * @param peripheral Device that failed to connect.
 * @param error Native connection error.
 */
- (void)centralManager:(CBCentralManager*)central
    didFailToConnectPeripheral:(CBPeripheral*)peripheral
                         error:(NSError*)error {
    if (central != manager_ || peripheral != peer_) {
        return;
    }
    peer_.delegate     = nil;
    peer_              = nil;
    closing_           = false;
    const auto failure = Translate(error);
    [self Complete:AppleOperation::CONNECT
             error:failure == Error::NONE ? Error::DISCONNECTED : failure];
    [self Complete:AppleOperation::DISCONNECT error:Error::NONE];
}

/**
 * @brief Clears link state and wakes pending GATT or notification readers.
 * @param central Controller reporting the disconnect.
 * @param peripheral Device that disconnected.
 * @param error Platform reason, if provided.
 */
- (void)centralManager:(CBCentralManager*)central
    didDisconnectPeripheral:(CBPeripheral*)peripheral
                      error:(NSError*)error {
    if (central != manager_ || peripheral != peer_) {
        return;
    }
    (void)error;
    peer_.delegate  = nil;
    peer_           = nil;
    closing_        = false;
    services_ready_ = false;
    attribute_      = nil;
    notifications_->End();
    if (pending_ != AppleOperation::SCAN && pending_ != AppleOperation::STATUS) {
        [self Complete:pending_
                 error:pending_ == AppleOperation::DISCONNECT ? Error::NONE : Error::DISCONNECTED];
    }
}

/**
 * @brief Discovers the characteristics for every reported service.
 * @param peripheral Active peripheral.
 * @param error Discovery failure, if any.
 */
- (void)peripheral:(CBPeripheral*)peripheral didDiscoverServices:(NSError*)error {
    if (peripheral != peer_ || pending_ != AppleOperation::SERVICES) {
        return;
    }
    remaining_services_ = peripheral.services.count;
    if (error || remaining_services_ == 0) {
        services_ready_ = error == nil;
        [self Complete:AppleOperation::SERVICES error:Translate(error)];
        return;
    }
    for (CBService* service in peripheral.services) {
        [peripheral discoverCharacteristics:nil forService:service];
    }
}

/**
 * @brief Completes discovery once the entire GATT snapshot is ready.
 * @param peripheral Active peripheral.
 * @param service Service whose characteristics were discovered.
 * @param error Discovery failure, if any.
 */
- (void)peripheral:(CBPeripheral*)peripheral
    didDiscoverCharacteristicsForService:(CBService*)service
                                   error:(NSError*)error {
    if (peripheral != peer_ || pending_ != AppleOperation::SERVICES ||
        ![peripheral.services containsObject:service]) {
        return;
    }
    // Tear down the discovery on failure to prevent stale callbacks on a retry.
    if (error) {
        [self Complete:AppleOperation::SERVICES error:Translate(error)];
        [self ClosePeer];
    } else if (--remaining_services_ == 0) {
        services_ready_ = true;
        [self Complete:AppleOperation::SERVICES error:Error::NONE];
    }
}

/**
 * @brief Invalidates the GATT snapshot if the peer changes its service database.
 * @param peripheral Active peripheral.
 * @param invalidatedServices Services that should no longer be used.
 */
- (void)peripheral:(CBPeripheral*)peripheral
    didModifyServices:(NSArray<CBService*>*)invalidatedServices {
    if (peripheral == peer_ && invalidatedServices.count) {
        services_ready_ = false;
        if (pending_ == AppleOperation::SERVICES || pending_ == AppleOperation::READ ||
            pending_ == AppleOperation::WRITE || pending_ == AppleOperation::NOTIFY ||
            pending_ == AppleOperation::WRITE_READY) {
            [self Complete:pending_ error:Error::DISCONNECTED];
            [self ClosePeer];
        }
    }
}

/**
 * @brief Delivers a read result or a subscribed update.
 * @param peripheral Device that supplied the value.
 * @param characteristic Characteristic whose value changed.
 * @param error Native read or notification failure.
 */
- (void)peripheral:(CBPeripheral*)peripheral
    didUpdateValueForCharacteristic:(CBCharacteristic*)characteristic
                              error:(NSError*)error {
    if (peripheral != peer_ || closing_) {
        return;
    }
    if (pending_ == AppleOperation::READ && characteristic == attribute_) {
        value_ = error ? Bytes{} : CopyBytes(characteristic.value);
        [self Complete:AppleOperation::READ error:Translate(error)];
    } else if (!error && characteristic.isNotifying) {
        notifications_->Push(
            {NormalizeUuid(Text(characteristic.service.UUID.UUIDString)),
             NormalizeUuid(Text(characteristic.UUID.UUIDString)),
             CopyBytes(characteristic.value)});
    }
}

/**
 * @brief Delivers the response to an acknowledged write.
 * @param peripheral Device that acknowledged the write.
 * @param characteristic Characteristic written.
 * @param error ATT error, if present.
 */
- (void)peripheral:(CBPeripheral*)peripheral
    didWriteValueForCharacteristic:(CBCharacteristic*)characteristic
                             error:(NSError*)error {
    if (peripheral == peer_ && characteristic == attribute_) {
        [self Complete:AppleOperation::WRITE error:Translate(error)];
    }
}

/**
 * @brief Signals when CoreBluetooth can send another unacknowledged write.
 * @param peripheral Peripheral with room in its write queue.
 */
- (void)peripheralIsReadyToSendWriteWithoutResponse:(CBPeripheral*)peripheral {
    if (peripheral == peer_) {
        [self Complete:AppleOperation::WRITE_READY error:Error::NONE];
    }
}

/**
 * @brief Delivers the result of a request to change notification state.
 * @param peripheral Device hosting the attribute.
 * @param characteristic Attribute whose notification state changed.
 * @param error Native subscription error, if present.
 */
- (void)peripheral:(CBPeripheral*)peripheral
    didUpdateNotificationStateForCharacteristic:(CBCharacteristic*)characteristic
                                          error:(NSError*)error {
    if (peripheral == peer_ && characteristic == attribute_) {
        [self Complete:AppleOperation::NOTIFY error:Translate(error)];
    }
}

@end

namespace XOS::Bluetooth::Detail {
namespace {

/**
 * @brief Maximum connect duration, standard GATT timeout and teardown timeout in milliseconds.
 */
constexpr auto kConnectTimeout   = std::chrono::seconds(20);
constexpr auto kOperationTimeout = std::chrono::seconds(12);
constexpr auto kCloseTimeout     = std::chrono::seconds(4);

/**
 * @brief A CoreBluetooth session with a private delegate queue for synchronous and async clients.
 */
class AppleBackend final : public Backend {
public:

    /**
     * @brief Creates a dispatch queue and delegate without starting Bluetooth or asking permission.
     */
    AppleBackend()
        : queue_(dispatch_queue_create("org.xos.bluetooth.corebluetooth", DISPATCH_QUEUE_SERIAL)),
          delegate_([NXRBluetoothDelegate new]) {
        delegate_->notifications_ = NotificationSink();
        delegate_->peripherals_   = [NSMutableDictionary new];
    }

    /**
     * @brief Stops native activity and clears weak delegate connections before teardown.
     */
    ~AppleBackend() override {
        dispatch_sync(queue_, ^{
          [delegate_->manager_ stopScan];
          [delegate_ ClosePeer];
          delegate_->peer_.delegate    = nil;
          delegate_->manager_.delegate = nil;
        });
    }

    /**
     * @brief Returns controller state if already authorized or started.
     * @return Adapter snapshot, with unknown power while authorization is pending.
     */
    Result<AdapterStatus> GetStatus() override {
        __block bool started = false;
        dispatch_sync(queue_, ^{
          started = delegate_->manager_ != nil;
        });
        const auto access = Authorization();
        if (access == Access::DENIED || (!started && access != Access::ALLOWED)) {
            return AdapterStatus{.access_ = access};
        }
        const auto error = WaitForState();
        if (error != Error::NONE) {
            return error;
        }
        __block AdapterStatus status;
        dispatch_sync(queue_, ^{
          status = Status(delegate_->manager_.state);
        });
        return status;
    }

    /**
     * @brief Scans using the controller's native LE advertisement discovery.
     * @param duration Scan window in milliseconds.
     * @return Devices seen during this scan or a controller failure.
     */
    Result<std::vector<Device>> Scan(std::chrono::milliseconds duration) override {
        const auto error = RequireRadio();
        if (error != Error::NONE) {
            return error;
        }
        const auto scan = Await(AppleOperation::SCAN, duration, ^{
          delegate_->devices_.clear();
          [delegate_->peripherals_ removeAllObjects];
          [delegate_->manager_ scanForPeripheralsWithServices:nil options:nil];
        });
        __block std::vector<Device> devices;
        dispatch_sync(queue_, ^{
          [delegate_->manager_ stopScan];
          devices.reserve(delegate_->devices_.size());
          for (auto& [id, device] : delegate_->devices_) {
              devices.push_back(std::move(device));
          }
          delegate_->devices_.clear();
        });
        if (scan != Error::TIMEOUT && scan != Error::NONE) {
            return scan;
        }
        return devices;
    }

    /**
     * @brief Connects to a recent scan result using its opaque UUID.
     * @param deviceId ID retained by the most recent scan.
     * @return Connection result.
     */
    Action Connect(const std::string& deviceId) override {
        const auto radio = RequireRadio();
        if (radio != Error::NONE) {
            return radio;
        }
        return AsAction(Await(AppleOperation::CONNECT, kConnectTimeout, ^{
          if (delegate_->peer_) {
              const bool same = Text(delegate_->peer_.identifier.UUIDString) == deviceId;
              [delegate_ Complete:AppleOperation::CONNECT
                            error:same && !delegate_->closing_ &&
                                          delegate_->peer_.state == CBPeripheralStateConnected
                                      ? Error::NONE
                                      : Error::BUSY];
              return;
          }
          NSString*     key  = [NSString stringWithUTF8String:deviceId.c_str()];
          CBPeripheral* peer = key ? delegate_->peripherals_[key] : nil;
          if (!peer) {
              [delegate_ Complete:AppleOperation::CONNECT error:Error::NOT_FOUND];
              return;
          }
          delegate_->peer_ = peer;
          peer.delegate    = delegate_;
          [delegate_->manager_ connectPeripheral:peer options:nil];
        }));
    }

    /**
     * @brief Cancels the current link and waits for CoreBluetooth's disconnect callback.
     * @return Teardown result.
     */
    Action Disconnect() override {
        return AsAction(Await(AppleOperation::DISCONNECT, kCloseTimeout, ^{
          [delegate_ ClosePeer];
          if (!delegate_->peer_) {
              [delegate_ Complete:AppleOperation::DISCONNECT error:Error::NONE];
          }
        }));
    }

    /**
     * @brief Discovers all services and characteristics on the connected device.
     * @return Remote service snapshot or a GATT failure.
     */
    Result<std::vector<Service>> GetServices() override {
        const auto error = EnsureServices();
        if (error != Error::NONE) {
            return error;
        }
        __block Result<std::vector<Service>> result = Error::DISCONNECTED;
        dispatch_sync(queue_, ^{
          if (!HasPeer()) {
              return;
          }
          if (!delegate_->services_ready_) {
              result = Error::BUSY;
              return;
          }
          std::vector<Service> services;
          for (CBService* item in delegate_->peer_.services) {
              Service service{
                  .uuid_ = NormalizeUuid(Text(item.UUID.UUIDString)), .characteristics_ = {}};
              for (CBCharacteristic* attribute in item.characteristics) {
                  const auto flags = attribute.properties;
                  service.characteristics_.push_back({
                      .uuid_      = NormalizeUuid(Text(attribute.UUID.UUIDString)),
                      .can_read_  = (flags & CBCharacteristicPropertyRead) != 0,
                      .can_write_ = (flags & CBCharacteristicPropertyWrite) != 0,
                      .can_write_without_response_ =
                          (flags & CBCharacteristicPropertyWriteWithoutResponse) != 0,
                      .can_notify_   = (flags & CBCharacteristicPropertyNotify) != 0,
                      .can_indicate_ = (flags & CBCharacteristicPropertyIndicate) != 0,
                  });
              }
              services.push_back(std::move(service));
          }
          result = std::move(services);
        });
        return result;
    }

    /**
     * @brief Reads the specified characteristic using the native GATT client.
     * @param serviceUuid Canonical service identifier.
     * @param characteristicUuid Canonical characteristic identifier.
     * @return Value or a GATT failure.
     */
    Result<Bytes> Read(std::string_view serviceUuid, std::string_view characteristicUuid) override {
        const auto error = Perform(
            AppleOperation::READ, serviceUuid, characteristicUuid, ^(CBCharacteristic* attribute) {
              if (attribute.isNotifying) {
                  // CoreBluetooth uses the same callback for reads and notifications.
                  [delegate_ Complete:AppleOperation::READ error:Error::BUSY];
                  return;
              }
              if (!(attribute.properties & CBCharacteristicPropertyRead)) {
                  [delegate_ Complete:AppleOperation::READ error:Error::UNSUPPORTED];
                  return;
              }
              [delegate_->peer_ readValueForCharacteristic:attribute];
            });
        if (error != Error::NONE) {
            return error;
        }
        __block Bytes value;
        dispatch_sync(queue_, ^{
          value = std::move(delegate_->value_);
        });
        return value;
    }

    /**
     * @brief Writes a characteristic, respecting CoreBluetooth's GATT queue and MTU limits.
     * @param serviceUuid Canonical service identifier.
     * @param characteristicUuid Canonical characteristic identifier.
     * @param value Bytes borrowed for the duration of this call.
     * @param mode Whether to wait for a write response.
     * @return Write result.
     */
    Action Write(
        std::string_view              serviceUuid,
        std::string_view              characteristicUuid,
        std::span<const std::uint8_t> value,
        WriteMode                     mode) override {
        if (mode == WriteMode::WITHOUT_RESPONSE) {
            const auto ready = Await(AppleOperation::WRITE_READY, kOperationTimeout, ^{
              if (!HasPeer()) {
                  [delegate_ Complete:AppleOperation::WRITE_READY error:Error::DISCONNECTED];
              } else if (delegate_->peer_.canSendWriteWithoutResponse) {
                  [delegate_ Complete:AppleOperation::WRITE_READY error:Error::NONE];
              }
            });
            if (ready != Error::NONE) {
                return ready;
            }
        }
        return AsAction(Perform(
            AppleOperation::WRITE, serviceUuid, characteristicUuid, ^(CBCharacteristic* attribute) {
              const bool withResponse = mode == WriteMode::WITH_RESPONSE;
              const auto type         = withResponse ? CBCharacteristicWriteWithResponse
                                                     : CBCharacteristicWriteWithoutResponse;
              const auto property     = withResponse ? CBCharacteristicPropertyWrite
                                                     : CBCharacteristicPropertyWriteWithoutResponse;
              if (!(attribute.properties & property)) {
                  [delegate_ Complete:AppleOperation::WRITE error:Error::UNSUPPORTED];
                  return;
              }
              if (value.size() > [delegate_->peer_ maximumWriteValueLengthForType:type]) {
                  [delegate_ Complete:AppleOperation::WRITE error:Error::INVALID_ARGUMENT];
                  return;
              }
              NSData* data = [NSData dataWithBytes:value.data() length:value.size()];
              [delegate_->peer_ writeValue:data forCharacteristic:attribute type:type];
              if (!withResponse) {
                  [delegate_ Complete:AppleOperation::WRITE error:Error::NONE];
              }
            }));
    }

    /**
     * @brief Changes the native notification or indication subscription on one attribute.
     * @param serviceUuid Canonical service identifier.
     * @param characteristicUuid Canonical characteristic identifier.
     * @param enabled Whether to receive characteristic updates.
     * @return Subscription result.
     */
    Action SetNotifications(
        std::string_view serviceUuid,
        std::string_view characteristicUuid,
        bool             enabled) override {
        return AsAction(Perform(
            AppleOperation::NOTIFY,
            serviceUuid,
            characteristicUuid,
            ^(CBCharacteristic* attribute) {
              const auto flags = CBCharacteristicPropertyNotify | CBCharacteristicPropertyIndicate;
              if (!(attribute.properties & flags)) {
                  [delegate_ Complete:AppleOperation::NOTIFY error:Error::UNSUPPORTED];
              } else if (static_cast<bool>(attribute.isNotifying) == enabled) {
                  [delegate_ Complete:AppleOperation::NOTIFY error:Error::NONE];
              } else {
                  [delegate_->peer_ setNotifyValue:enabled forCharacteristic:attribute];
              }
            }));
    }

private:

    /**
     * @brief Converts an internal completion code into an action result.
     * @param error Completion code.
     * @return The equivalent action result.
     */
    static Action AsAction(Error error) {
        return error == Error::NONE ? Action(std::monostate{}) : Action(error);
    }

    /**
     * @brief Starts an operation on the delegate queue and waits on the caller's thread.
     * @param operation Tag of the callback expected to finish the operation.
     * @param timeout Maximum wait in milliseconds.
     * @param start Block that initiates the native request.
     * @return Operation completion status.
     */
    Error Await(AppleOperation operation, std::chrono::milliseconds timeout, void (^start)()) {
        dispatch_semaphore_t completed = dispatch_semaphore_create(0);
        dispatch_sync(queue_, ^{
          delegate_->completed_ = completed;
          delegate_->pending_   = operation;
          delegate_->error_     = Error::TIMEOUT;
          start();
        });
        const auto nanos = std::chrono::duration_cast<std::chrono::nanoseconds>(timeout).count();
        dispatch_semaphore_wait(completed, dispatch_time(DISPATCH_TIME_NOW, nanos));
        __block Error error;
        dispatch_sync(queue_, ^{
          error                 = delegate_->error_;
          delegate_->pending_   = AppleOperation::IDLE;
          delegate_->completed_ = nil;
          delegate_->attribute_ = nil;
          if (error == Error::TIMEOUT && operation != AppleOperation::STATUS &&
              operation != AppleOperation::SCAN) {
              // A late callback must never be mistaken for a retry of the same operation.
              [delegate_ ClosePeer];
          }
        });
        return error;
    }

    /**
     * @brief Creates or waits for the native controller, which may ask for authorization.
     * @return Success when the first usable controller state has arrived.
     */
    Error WaitForState() {
        if (Authorization() == Access::DENIED) {
            return Error::PERMISSION_DENIED;
        }
        return Await(AppleOperation::STATUS, kOperationTimeout, ^{
          if (!delegate_->manager_) {
              // A missing usage description can make the privacy subsystem terminate the host.
              NSString* description = [[NSBundle mainBundle]
                  objectForInfoDictionaryKey:@"NSBluetoothAlwaysUsageDescription"];
              if (![description isKindOfClass:[NSString class]] || !description.length) {
                  [delegate_ Complete:AppleOperation::STATUS error:Error::PERMISSION_DENIED];
                  return;
              }
              delegate_->manager_ = [[CBCentralManager alloc] initWithDelegate:delegate_
                                                                         queue:queue_];
          }
          const auto state = delegate_->manager_.state;
          if (state != CBManagerStateUnknown && state != CBManagerStateResetting) {
              [delegate_ Complete:AppleOperation::STATUS error:Error::NONE];
          }
        });
    }

    /**
     * @brief Confirms that CoreBluetooth can perform radio operations.
     * @return The precise failure reported by the controller, or NONE.
     */
    Error RequireRadio() {
        const auto error = WaitForState();
        if (error != Error::NONE) {
            return error;
        }
        __block Error radio;
        dispatch_sync(queue_, ^{
          radio = CheckRadio(delegate_->manager_.state);
        });
        return radio;
    }

    /**
     * @brief Checks the link on the delegate queue.
     * @return Whether the peer is connected and available for GATT requests.
     */
    bool HasPeer() const {
        return delegate_->peer_ && !delegate_->closing_ &&
               delegate_->peer_.state == CBPeripheralStateConnected;
    }

    /**
     * @brief Discovers or reuses the connected peer's complete GATT graph.
     * @return Discovery result.
     */
    Error EnsureServices() {
        return Await(AppleOperation::SERVICES, kOperationTimeout, ^{
          if (!HasPeer()) {
              [delegate_ Complete:AppleOperation::SERVICES error:Error::DISCONNECTED];
          } else if (delegate_->services_ready_) {
              [delegate_ Complete:AppleOperation::SERVICES error:Error::NONE];
          } else {
              [delegate_->peer_ discoverServices:nil];
          }
        });
    }

    /**
     * @brief Locates a characteristic on the delegate queue and issues an operation.
     * @param operation Callback tag expected from the request.
     * @param serviceUuid Canonical service identifier.
     * @param characteristicUuid Canonical characteristic identifier.
     * @param start Native action to take on the matching characteristic.
     * @return GATT result or lookup failure.
     */
    Error Perform(
        AppleOperation   operation,
        std::string_view serviceUuid,
        std::string_view characteristicUuid,
        void (^start)(CBCharacteristic*)) {
        const auto error = EnsureServices();
        if (error != Error::NONE) {
            return error;
        }
        return Await(operation, kOperationTimeout, ^{
          if (!HasPeer()) {
              [delegate_ Complete:operation error:Error::DISCONNECTED];
              return;
          }
          if (!delegate_->services_ready_) {
              [delegate_ Complete:operation error:Error::BUSY];
              return;
          }
          for (CBService* service in delegate_->peer_.services) {
              if (NormalizeUuid(Text(service.UUID.UUIDString)) != serviceUuid) {
                  continue;
              }
              for (CBCharacteristic* attribute in service.characteristics) {
                  if (NormalizeUuid(Text(attribute.UUID.UUIDString)) == characteristicUuid) {
                      delegate_->attribute_ = attribute;
                      start(attribute);
                      return;
                  }
              }
          }
          [delegate_ Complete:operation error:Error::NOT_FOUND];
        });
    }

    /**
     * @brief Serial queue owning the state of the controller and active peripheral.
     */
    dispatch_queue_t queue_;
    /**
     * @brief Delegate strongly retained by the backend until native callbacks stop.
     */
    NXRBluetoothDelegate* delegate_;
};

}  // namespace

/**
 * @brief Creates a CoreBluetooth transport for this Apple target.
 * @return The owned Apple backend.
 */
std::unique_ptr<Backend> CreateNativeBackend() {
    return std::make_unique<AppleBackend>();
}

}  // namespace XOS::Bluetooth::Detail
