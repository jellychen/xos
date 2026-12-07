/**
 * @file tray-item.h
 * @brief Owns a published system tray item.
 */

#ifndef NXR_PLATFORM_BACKEND_DESKTOP_TRAY_ITEM_H
#define NXR_PLATFORM_BACKEND_DESKTOP_TRAY_ITEM_H

#include "../api.h"
#include "tray-event.h"

#include <memory>

namespace XOS::Platform {

namespace Internal {
template <class Event>
class SystemEventWorker;
}

/**
 * @brief Keeps an item visible in the system tray or menu bar until removed.
 */
class TrayItem final {
public:

    /**
     * @brief Removes the item and stops future callbacks.
     */
    NXR_PLATFORM_API ~TrayItem();

    /**
     * @brief Transfers ownership of a tray item.
     * @param other Item to transfer.
     */
    NXR_PLATFORM_API TrayItem(TrayItem&& other) noexcept;

    /**
     * @brief Removes the previous item and takes ownership of another.
     * @param other Item to transfer.
     * @return This item.
     */
    NXR_PLATFORM_API TrayItem& operator=(TrayItem&& other) noexcept;

    /**
     * @brief Removes the item and releases the application's callback captures.
     * @details Concurrent removal calls may share one handle. Moving or destroying the
     * handle requires exclusive access.
     * External removal waits for an active callback to finish. Removal from a backend callback
     * or capture destructor leaves cleanup to the worker. On macOS, removal from another
     * thread is queued on the main run loop.
     */
    NXR_PLATFORM_API void Remove() noexcept;

private:

    friend class Backend;

    /**
     * @brief Owns a native tray resource and callback worker.
     * @param registration Native cleanup token.
     * @param worker Callback worker.
     */
    TrayItem(
        std::shared_ptr<void>                                   registration,
        std::shared_ptr<Internal::SystemEventWorker<TrayEvent>> worker);

    /**
     * @brief Removes the native item on release.
     */
    std::shared_ptr<void> registration_;
    /**
     * @brief Serializes the published item's callbacks.
     */
    std::shared_ptr<Internal::SystemEventWorker<TrayEvent>> worker_;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_DESKTOP_TRAY_ITEM_H
