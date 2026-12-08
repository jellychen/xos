/**
 * @file global-input-subscription.cc
 * @brief Validates desktop input subscriptions and owns serial callback delivery.
 */

#include "global-input-subscription.h"
#include "../backend-internal.h"
#include "../desktop-internal.h"
#if defined(NXR_PLATFORM_HAS_GLOBAL_INPUT)
#include "../system-event-worker.h"
#endif

#include <system_error>

namespace XOS::Platform {

/**
 * @brief Takes ownership of the native listener and callback worker.
 * @param registration Native cleanup token.
 * @param worker Worker that serializes callbacks.
 */
GlobalInputSubscription::GlobalInputSubscription(
    std::shared_ptr<void>                                          registration,
    std::shared_ptr<Internal::SystemEventWorker<GlobalInputEvent>> worker)
    : registration_(std::move(registration)), worker_(std::move(worker)) {
}

/**
 * @brief Cancels the subscription before releasing the handle.
 */
GlobalInputSubscription::~GlobalInputSubscription() {
    Cancel();
}

/**
 * @brief Transfers the listener and callback worker.
 * @param other Handle to move from.
 */
GlobalInputSubscription::GlobalInputSubscription(GlobalInputSubscription&& other) noexcept =
    default;

/**
 * @brief Cancels the previous listener before taking ownership of another.
 * @param other Handle to move from.
 * @return This handle.
 */
GlobalInputSubscription& GlobalInputSubscription::operator=(
    GlobalInputSubscription&& other) noexcept {
    if (this != &other) {
        Cancel();
        registration_ = std::move(other.registration_);
        worker_       = std::move(other.worker_);
    }
    return *this;
}

/**
 * @brief Cancels pending delivery and releases the native listener once.
 */
void GlobalInputSubscription::Cancel() noexcept {
    (void)CancelAndWait(std::chrono::milliseconds::max());
}

/**
 * @brief Stops delivery and checks that the callback and native listener have been released.
 * @param timeout Maximum time to wait externally.
 * @return Whether shutdown completed or the handle is empty.
 */
bool GlobalInputSubscription::CancelAndWait(
    [[maybe_unused]] std::chrono::milliseconds timeout) noexcept {
#if defined(NXR_PLATFORM_HAS_GLOBAL_INPUT)
    const auto worker = worker_;
    return !worker || worker->StopAndWait(registration_, timeout);
#else
    return true;
#endif
}

/**
 * @brief Starts a read-only desktop listener and dispatches events to a backend worker.
 * @param device Devices to observe.
 * @param callback Application callback for observed input.
 * @return Owning subscription or a registration error.
 */
Result<GlobalInputSubscription> Backend::SubscribeGlobalInput(
    GlobalInputDevice   device,
    GlobalInputCallback callback) const {
    if (!callback || (device != GlobalInputDevice::KEYBOARD && device != GlobalInputDevice::MOUSE &&
                      device != GlobalInputDevice::KEYBOARD_AND_MOUSE)) {
        return Error{
            ErrorCode::INVALID_ARGUMENT, "Valid input devices and a callback are required"};
    }

#if defined(NXR_PLATFORM_HAS_GLOBAL_INPUT)
    using Worker = Internal::SystemEventWorker<GlobalInputEvent>;
    try {
        auto worker = std::make_shared<Worker>(
            std::move(callback), GlobalInputEvent{.kind_ = GlobalInputEventKind::EVENTS_DROPPED});
        auto registration = Internal::ObserveNativeGlobalInput(
            device, [weak = std::weak_ptr<Worker>(worker)](const GlobalInputEvent& event) {
                if (const auto active = weak.lock()) {
                    switch (event.kind_) {
                    case GlobalInputEventKind::SOURCE_LOST:    active->End(event); break;
                    case GlobalInputEventKind::EVENTS_DROPPED: active->MarkDiscontinuity(); break;
                    default:                                   active->Send(event); break;
                    }
                }
            });
        if (auto* error = std::get_if<Error>(&registration)) {
            return std::move(*error);
        }
        worker->Start();
        return GlobalInputSubscription(
            std::get<std::shared_ptr<void>>(std::move(registration)), std::move(worker));
    } catch (const std::system_error& error) {
        return Error{ErrorCode::SYSTEM_ERROR, error.what()};
    }
#else
    return Internal::Unsupported();
#endif
}

/**
 * @brief Starts the desktop's input permission flow when authorization is required.
 * @return Success or a platform access error.
 */
ActionResult Backend::RequestGlobalInputAccess() const {
    switch (Query(Capability::GLOBAL_INPUT)) {
    case Availability::AVAILABLE:              return std::monostate{};
    case Availability::AUTHORIZATION_REQUIRED: return RequestPointerAccess();
    case Availability::UNAVAILABLE:            return Internal::Unavailable("Global input is unavailable");
    case Availability::UNSUPPORTED:            return Internal::Unsupported();
    }
    return Internal::Unsupported();
}

}  // namespace XOS::Platform
