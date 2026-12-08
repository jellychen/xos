/**
 * @file tray-item.cc
 * @brief Publishes system tray items and dispatches their interactions.
 */

#include "tray-item.h"
#include "../backend-internal.h"
#include "../desktop-internal.h"
#if defined(NXR_PLATFORM_HAS_SYSTEM_TRAY)
#include "../system-event-worker.h"
#endif
#include "common/files/util.h"

#include <system_error>
#include <unordered_set>

namespace XOS::Platform {

/**
 * @brief Takes ownership of the native item and its delivery worker.
 * @param registration Token that removes the item when released.
 * @param worker Worker that serializes tray callbacks.
 */
TrayItem::TrayItem(
    std::shared_ptr<void>                                   registration,
    std::shared_ptr<Internal::SystemEventWorker<TrayEvent>> worker)
    : registration_(std::move(registration)), worker_(std::move(worker)) {
}

/**
 * @brief Removes the tray item before releasing the handle.
 */
TrayItem::~TrayItem() {
    Remove();
}

/**
 * @brief Transfers the native item and its worker to this handle.
 * @param other Item to transfer.
 */
TrayItem::TrayItem(TrayItem&& other) noexcept = default;

/**
 * @brief Removes the current tray item before adopting another registration.
 * @param other Item to transfer.
 * @return The destination item.
 */
TrayItem& TrayItem::operator=(TrayItem&& other) noexcept {
    if (this != &other) {
        Remove();
        registration_ = std::move(other.registration_);
        worker_       = std::move(other.worker_);
    }
    return *this;
}

/**
 * @brief Stops pending interactions and releases the native tray token once.
 */
void TrayItem::Remove() noexcept {
    (void)RemoveAndWait(std::chrono::milliseconds::max());
}

/**
 * @brief Stops tray callbacks and checks whether the backend released its registration.
 * @param timeout Maximum time to wait externally.
 * @return Whether backend cleanup completed or the handle is empty.
 */
bool TrayItem::RemoveAndWait([[maybe_unused]] std::chrono::milliseconds timeout) noexcept {
#if defined(NXR_PLATFORM_HAS_SYSTEM_TRAY)
    const auto worker = worker_;
    return !worker || worker->StopAndWait(registration_, timeout);
#else
    return true;
#endif
}

/**
 * @brief Validates tray actions and publishes the item before starting callback delivery.
 * @param options Icon, tooltip and action IDs supplied to the platform adapter.
 * @param callback Application callback run on a serial backend worker.
 * @return An owning item or the reason publication failed.
 */
Result<TrayItem> Backend::AddTrayItem(const TrayItemOptions& options, TrayCallback callback) const {
    if (!callback) {
        return Error{ErrorCode::INVALID_ARGUMENT, "A tray callback is required"};
    }
    if (!options.icon_.empty() && !XOS::Common::IsValidFilePath(options.icon_)) {
        return Error{ErrorCode::INVALID_ARGUMENT, "A valid tray icon path is required"};
    }
    if (!Internal::ValidNativeText(options.tooltip_)) {
        return Error{ErrorCode::INVALID_ARGUMENT, "The tray tooltip must be valid UTF-8 text"};
    }
    std::unordered_set<std::uint32_t> identifiers;
    for (const auto& item : options.menu_) {
        if (!item.id_ || item.label_.empty() || !Internal::ValidNativeText(item.label_) ||
            !identifiers.insert(item.id_).second) {
            return Error{
                ErrorCode::INVALID_ARGUMENT, "Tray actions need unique nonzero IDs and labels"};
        }
    }

#if defined(NXR_PLATFORM_HAS_SYSTEM_TRAY)
    using Worker = Internal::SystemEventWorker<TrayEvent>;
    try {
        auto worker       = std::make_shared<Worker>(std::move(callback));
        auto registration = Internal::AddNativeTrayItem(
            options, [weak = std::weak_ptr<Worker>(worker)](const TrayEvent& event) {
                if (const auto active = weak.lock()) {
                    active->Send(event);
                }
            });
        if (auto* error = std::get_if<Error>(&registration)) {
            return std::move(*error);
        }
        worker->Start();
        return TrayItem(
            std::get<std::shared_ptr<void>>(std::move(registration)), std::move(worker));
    } catch (const std::system_error& error) {
        return Error{ErrorCode::SYSTEM_ERROR, error.what()};
    }
#else
    return Internal::Unsupported();
#endif
}

}  // namespace XOS::Platform
