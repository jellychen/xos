/**
 * @file global-shortcut-subscription.cc
 * @brief Registers shortcuts and manages callback and registration lifetimes.
 */

#include "global-shortcut-subscription.h"
#include "../backend-internal.h"
#include "../desktop-internal.h"
#if defined(NXR_PLATFORM_HAS_GLOBAL_SHORTCUT)
#include "../system-event-worker.h"
#endif

#include <system_error>

namespace XOS::Platform {

/**
 * @brief Takes ownership of the shortcut registration and its delivery worker.
 * @param registration Token that unregisters the shortcut when released.
 * @param worker Worker that serializes the application callback.
 */
GlobalShortcutSubscription::GlobalShortcutSubscription(
    std::shared_ptr<void>                              registration,
    std::shared_ptr<Internal::SystemEventWorker<bool>> worker)
    : registration_(std::move(registration)), worker_(std::move(worker)) {
}

/**
 * @brief Cancels the shortcut before releasing the handle.
 */
GlobalShortcutSubscription::~GlobalShortcutSubscription() {
    Cancel();
}

/**
 * @brief Transfers the native token and worker together.
 * @param other Handle to transfer.
 */
GlobalShortcutSubscription::GlobalShortcutSubscription(
    GlobalShortcutSubscription&& other) noexcept = default;

/**
 * @brief Releases the current shortcut before adopting another registration.
 * @param other Handle to transfer.
 * @return The destination subscription.
 */
GlobalShortcutSubscription& GlobalShortcutSubscription::operator=(
    GlobalShortcutSubscription&& other) noexcept {
    if (this != &other) {
        Cancel();
        registration_ = std::move(other.registration_);
        worker_       = std::move(other.worker_);
    }
    return *this;
}

/**
 * @brief Discards pending activations and releases the native shortcut once.
 */
void GlobalShortcutSubscription::Cancel() noexcept {
    (void)CancelAndWait(std::chrono::milliseconds::max());
}

/**
 * @brief Stops activation delivery and waits for the backend to release its ownership.
 * @param timeout Maximum time to wait externally.
 * @return Whether backend cleanup completed or the handle is empty.
 */
bool GlobalShortcutSubscription::CancelAndWait(
    [[maybe_unused]] std::chrono::milliseconds timeout) noexcept {
#if defined(NXR_PLATFORM_HAS_GLOBAL_SHORTCUT)
    const auto worker = worker_;
    return !worker || worker->StopAndWait(registration_, timeout);
#else
    return true;
#endif
}

/**
 * @brief Registers a valid combination before starting application callback delivery.
 * @param shortcut Key and modifiers to register with the desktop.
 * @param callback Application callback run on a serial backend worker.
 * @return An owning subscription or the reason registration failed.
 */
Result<GlobalShortcutSubscription> Backend::SubscribeGlobalShortcut(
    GlobalShortcut   shortcut,
    ShortcutCallback callback) const {
    constexpr auto kModifiers = ShortcutModifier::SHIFT | ShortcutModifier::CONTROL |
                                ShortcutModifier::ALT | ShortcutModifier::META;
    if (!callback || shortcut.key_ > ShortcutKey::PAGE_DOWN ||
        (static_cast<unsigned>(shortcut.modifiers_) & ~static_cast<unsigned>(kModifiers))) {
        return Error{ErrorCode::INVALID_ARGUMENT, "A valid shortcut and callback are required"};
    }

#if defined(NXR_PLATFORM_HAS_GLOBAL_SHORTCUT)
    using Worker = Internal::SystemEventWorker<bool>;
    try {
        auto worker =
            std::make_shared<Worker>([callback = std::move(callback)](bool) { callback(); });
        auto registration = Internal::RegisterNativeGlobalShortcut(
            shortcut, [weak = std::weak_ptr<Worker>(worker)] {
                if (const auto active = weak.lock()) {
                    active->Send(true);
                }
            });
        if (auto* error = std::get_if<Error>(&registration)) {
            return std::move(*error);
        }
        worker->Start();
        return GlobalShortcutSubscription(
            std::get<std::shared_ptr<void>>(std::move(registration)), std::move(worker));
    } catch (const std::system_error& error) {
        return Error{ErrorCode::SYSTEM_ERROR, error.what()};
    }
#else
    return Internal::Unsupported();
#endif
}

}  // namespace XOS::Platform
