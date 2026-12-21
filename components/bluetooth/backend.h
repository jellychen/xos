/**
 * @file backend.h
 * @brief Defines the extension interface for a platform Bluetooth transport.
 */

#ifndef XOS_IO_BLUETOOTH_BACKEND_H
#define XOS_IO_BLUETOOTH_BACKEND_H

#include "device.h"
#include "notification.h"
#include "result.h"
#include "service.h"
#include "status.h"
#include "write-mode.h"

#include <chrono>
#include <memory>
#include <span>
#include <string_view>

namespace XOS::Bluetooth {

namespace Detail {
class NotificationQueue;
class Session;
}

/**
 * @brief Implements synchronous BLE primitives for one platform session.
 * @details Client serializes calls to the virtual methods. Native callbacks may deliver events
 * from any thread through NotificationSink. Overrides should bound native waits and report errors.
 * Derive from this class to add a transport supplied by the host or an external controller.
 * In builds without worker threads, host transports can serve synchronous commands only.
 * Call them from a single thread. Notification delivery and async commands are unavailable.
 */
class Backend {
public:

    /**
     * @brief Creates a backend with an initially disconnected notification queue.
     */
    Backend();

    /**
     * @brief Releases the backend after its outstanding calls finish.
     */
    virtual ~Backend();

    Backend(const Backend&)            = delete;
    Backend& operator=(const Backend&) = delete;

    /**
     * @brief Reads the default adapter state without requesting access.
     * @return Adapter presence, power and access, or an error.
     */
    [[nodiscard]] virtual Result<AdapterStatus> GetStatus();

    /**
     * @brief Scans for nearby Bluetooth LE advertisements.
     * @param duration Scan duration from 1 ms to 60 seconds.
     * @return The devices observed during this scan, or an error.
     */
    [[nodiscard]] virtual Result<std::vector<Device>> Scan(std::chrono::milliseconds duration);

    /**
     * @brief Connects to a device from this client's scan results.
     * @param deviceId Opaque ID of a previously scanned device.
     * @return Success after the link is ready for GATT operations, or an error.
     */
    [[nodiscard]] virtual Action Connect(const std::string& deviceId);

    /**
     * @brief Releases this client's current connection and notification subscriptions.
     * @return Success when already disconnected or after releasing the link.
     */
    [[nodiscard]] virtual Action Disconnect();

    /**
     * @brief Discovers services and characteristics on the connected device.
     * @return The remote GATT service list, or an error.
     */
    [[nodiscard]] virtual Result<std::vector<Service>> GetServices();

    /**
     * @brief Reads a remote GATT characteristic.
     * @param serviceUuid Service UUID in 16-, 32- or 128-bit form.
     * @param characteristicUuid Characteristic UUID in 16-, 32- or 128-bit form.
     * @return The value bytes, or an error.
     */
    [[nodiscard]] virtual Result<Bytes> Read(
        std::string_view serviceUuid,
        std::string_view characteristicUuid);

    /**
     * @brief Writes bytes to a remote GATT characteristic.
     * @param serviceUuid Service UUID in 16-, 32- or 128-bit form.
     * @param characteristicUuid Characteristic UUID in 16-, 32- or 128-bit form.
     * @param value Borrowed bytes. The async call copies them before returning.
     * @param mode Whether the remote device must acknowledge the write.
     * @return Success or the write failure.
     */
    [[nodiscard]] virtual Action Write(
        std::string_view              serviceUuid,
        std::string_view              characteristicUuid,
        std::span<const std::uint8_t> value,
        WriteMode                     mode);

    /**
     * @brief Enables or disables updates from a remote GATT characteristic.
     * @param serviceUuid Service UUID in 16-, 32- or 128-bit form.
     * @param characteristicUuid Characteristic UUID in 16-, 32- or 128-bit form.
     * @param enabled Whether future notifications should be received.
     * @return Success or an error from the subscription request.
     */
    [[nodiscard]] virtual Action SetNotifications(
        std::string_view serviceUuid,
        std::string_view characteristicUuid,
        bool             enabled);

protected:

    /**
     * @brief Starts notification delivery. Call when a new native connection becomes active.
     */
    void BeginNotifications();

    /**
     * @brief Publishes a characteristic update from a native callback.
     * @param notification Value and identity of the notifying characteristic.
     * @details The native callback must release borrowed backend pointers before destruction.
     */
    void PublishNotification(Notification&& notification);

    /**
     * @brief Wakes notification readers when the peer or adapter disconnects.
     */
    void ReportDisconnected();

    /**
     * @brief Shares the event queue with native callbacks that can outlive the backend.
     * @return Shared event queue with independent ownership.
     */
    [[nodiscard]] std::shared_ptr<Detail::NotificationQueue> NotificationSink() const;

private:

    friend class Detail::Session;

    /**
     * @brief Bounded queue fed by native subscriptions.
     */
    std::shared_ptr<Detail::NotificationQueue> notifications_;
};

}  // namespace XOS::Bluetooth

#endif  // XOS_IO_BLUETOOTH_BACKEND_H
