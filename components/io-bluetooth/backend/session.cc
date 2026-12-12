/**
 * @file session.cc
 * @brief Coordinates the notification stream with Bluetooth connection lifetime.
 */

#include "session.h"

#include "native.h"

namespace XOS::Bluetooth::Detail {

/**
 * @brief Resolves native support once, leaving unavailable sessions free of worker state.
 * @param backend Optional transport provided by the application.
 */
Session::Session(std::unique_ptr<Backend>&& backend)
    : support_(backend ? XOS::SystemSupport::SUPPORTED : IsCurrentSystemSupported()),
      backend_(backend ? std::move(backend) : CreateNativeBackend()) {
#if !defined(XOS_BLUETOOTH_NO_THREADS)
    if (backend_) {
        operations_.emplace();
    }
#endif
}

/**
 * @brief Finishes outstanding notification waits when the last session owner leaves.
 */
Session::~Session() {
#if !defined(XOS_BLUETOOTH_NO_THREADS)
    if (backend_) {
        backend_->notifications_->End();
    }
#endif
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
            backend.ReportDisconnected();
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
#if !defined(XOS_BLUETOOTH_NO_THREADS)
    if (support_ == XOS::SystemSupport::SUPPORTED && backend_) {
        return backend_->notifications_->Wait(timeout);
    }
#else
    static_cast<void>(timeout);
#endif
    return Error::UNSUPPORTED;
}

/**
 * @brief Registers a notification wait without taking the command lock.
 * @param timeout Maximum wait in milliseconds.
 * @return Future containing the notification or an error.
 */
Future<Result<Notification>> Session::WaitForNotificationAsync(std::chrono::milliseconds timeout) {
#if !defined(XOS_BLUETOOTH_NO_THREADS)
    if (support_ == XOS::SystemSupport::SUPPORTED && backend_) {
        return backend_->notifications_->WaitAsync(timeout);
    }
#else
    static_cast<void>(timeout);
#endif
    return CompletedFuture<Result<Notification>>(Error::UNSUPPORTED);
}

}  // namespace XOS::Bluetooth::Detail
