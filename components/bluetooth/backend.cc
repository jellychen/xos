/**
 * @file backend.cc
 * @brief Supplies safe defaults and notification delivery for Bluetooth transports.
 */

#include "backend.h"

#if !defined(XOS_BLUETOOTH_NO_THREADS)
#include "backend/notification-queue.h"
#endif

namespace XOS::Bluetooth {

/**
 * @brief Allocates the transport's notification queue.
 */
Backend::Backend() {
#if !defined(XOS_BLUETOOTH_NO_THREADS)
    notifications_ = std::make_shared<Detail::NotificationQueue>();
#endif
}

/**
 * @brief Releases the transport's notification queue reference.
 */
Backend::~Backend() = default;

/**
 * @brief Reports an operation unavailable on the base transport.
 * @return UNSUPPORTED.
 */
Result<AdapterStatus> Backend::GetStatus() {
    return Error::UNSUPPORTED;
}

/**
 * @brief Reports an operation unavailable on the base transport.
 * @return UNSUPPORTED.
 */
Result<std::vector<Device>> Backend::Scan(std::chrono::milliseconds) {
    return Error::UNSUPPORTED;
}

/**
 * @brief Reports an operation unavailable on the base transport.
 * @return UNSUPPORTED.
 */
Action Backend::Connect(const std::string&) {
    return Error::UNSUPPORTED;
}

/**
 * @brief Reports an operation unavailable on the base transport.
 * @return UNSUPPORTED.
 */
Action Backend::Disconnect() {
    return Error::UNSUPPORTED;
}

/**
 * @brief Reports an operation unavailable on the base transport.
 * @return UNSUPPORTED.
 */
Result<std::vector<Service>> Backend::GetServices() {
    return Error::UNSUPPORTED;
}

/**
 * @brief Reports an operation unavailable on the base transport.
 * @return UNSUPPORTED.
 */
Result<Bytes> Backend::Read(std::string_view, std::string_view) {
    return Error::UNSUPPORTED;
}

/**
 * @brief Reports an operation unavailable on the base transport.
 * @return UNSUPPORTED.
 */
Action
Backend::Write(std::string_view, std::string_view, std::span<const std::uint8_t>, WriteMode) {
    return Error::UNSUPPORTED;
}

/**
 * @brief Reports an operation unavailable on the base transport.
 * @return UNSUPPORTED.
 */
Action Backend::SetNotifications(std::string_view, std::string_view, bool) {
    return Error::UNSUPPORTED;
}

/**
 * @brief Starts notification delivery for a new native connection.
 */
void Backend::BeginNotifications() {
#if !defined(XOS_BLUETOOTH_NO_THREADS)
    notifications_->Begin();
#endif
}

/**
 * @brief Adds an owned native update to the waiting clients' queue.
 * @param notification Incoming event to move into the queue.
 */
void Backend::PublishNotification(Notification&& notification) {
#if !defined(XOS_BLUETOOTH_NO_THREADS)
    notifications_->Push(std::move(notification));
#else
    static_cast<void>(notification);
#endif
}

/**
 * @brief Ends the active notification stream after a native disconnect.
 */
void Backend::ReportDisconnected() {
#if !defined(XOS_BLUETOOTH_NO_THREADS)
    notifications_->End();
#endif
}

/**
 * @brief Retains the queue for safe late callback delivery.
 * @return Shared notification queue.
 */
std::shared_ptr<Detail::NotificationQueue> Backend::NotificationSink() const {
    return notifications_;
}

}  // namespace XOS::Bluetooth
