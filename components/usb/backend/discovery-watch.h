/**
 * @file discovery-watch.h
 * @brief Provides a nonblocking observation of platform USB arrival and removal notifications.
 */

#ifndef XOS_USB_BACKEND_DISCOVERY_WATCH_H
#define XOS_USB_BACKEND_DISCOVERY_WATCH_H

#include <memory>

namespace XOS::Usb::Detail {

/**
 * @brief A one-shot watch that checks for changes without dispatching user callbacks.
 */
class DiscoveryWatch {
public:

    /**
     * @brief Release any retained OS notification resources.
     */
    virtual ~DiscoveryWatch() = default;

    /**
     * @brief Check for a pending notification or an invalid notification registration.
     * @return True only when the watch is usable and has no reported change.
     */
    [[nodiscard]] virtual bool IsUnchanged() const noexcept = 0;
};

/**
 * @brief Register for arrival and removal before taking a device snapshot.
 * @return Owning watch, or null when notification monitoring is unavailable.
 * @throws std::bad_alloc If a native watch cannot be allocated.
 */
[[nodiscard]] std::unique_ptr<DiscoveryWatch> WatchDiscovery();

}  // namespace XOS::Usb::Detail

#endif  // XOS_USB_BACKEND_DISCOVERY_WATCH_H
