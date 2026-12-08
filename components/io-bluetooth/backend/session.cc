/**
 * @file session.cc
 * @brief Coordinates the notification stream with Bluetooth connection lifetime.
 */

#include "session.h"

namespace XOS::Bluetooth::Detail {

/**
 * @brief Finishes outstanding notification waits when the last session owner leaves.
 */
Session::~Session() {
    backend_->notifications_->End();
}

/**
 * @brief Connects the transport and enables notification delivery on success.
 * @param deviceId Opaque scan result identifier.
 * @return Transport connection result.
 */
Action Session::Connect(const std::string& deviceId) {
    return Invoke([&](Backend& backend) { return backend.Connect(deviceId); });
}

/**
 * @brief Disconnects from the remote peer and invalidates outstanding notification waits.
 * @return Transport disconnection result.
 */
Action Session::Disconnect() {
    return Invoke([](Backend& backend) {
        auto result = backend.Disconnect();
        if (result || result.GetError() == Error::DISCONNECTED) {
            backend.notifications_->End();
        }
        return result;
    });
}

/**
 * @brief Waits on the notification queue independently of native calls.
 * @param timeout Maximum wait in milliseconds.
 * @return Incoming notification or queue error.
 */
Result<Notification> Session::WaitForNotification(std::chrono::milliseconds timeout) {
    return backend_->notifications_->Wait(timeout);
}

/**
 * @brief Registers a notification wait without taking the command lock.
 * @param timeout Maximum wait in milliseconds.
 * @return Future containing the notification or an error.
 */
std::future<Result<Notification>> Session::WaitForNotificationAsync(
    std::chrono::milliseconds timeout) {
    return backend_->notifications_->WaitAsync(timeout);
}

}  // namespace XOS::Bluetooth::Detail
