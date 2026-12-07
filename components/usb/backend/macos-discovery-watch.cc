/**
 * @file macos-discovery-watch.cc
 * @brief Detects USB topology changes by checking the IOKit notification Mach queue.
 */

#include "discovery-watch.h"

#include <IOKit/IOKitLib.h>
#include <mach/mach.h>

namespace XOS::Usb::Detail {
namespace {

/**
 * @brief Provide a callback for IOKit registration. The port is checked without dispatching it.
 * @param context Unused callback context.
 * @param entries Undispatched registry notification iterator.
 */
void DeviceChanged([[maybe_unused]] void* context, [[maybe_unused]] io_iterator_t entries) {
}

/**
 * @brief Owns both USB topology notification registrations on a private Mach port.
 */
class MacDiscoveryWatch final : public DiscoveryWatch {
public:

    /**
     * @brief Release the notification iterators and any unread Mach notifications.
     */
    ~MacDiscoveryWatch() override {
        if (arrival_) {
            IOObjectRelease(arrival_);
        }
        if (removal_) {
            IOObjectRelease(removal_);
        }
        if (port_) {
            IONotificationPortDestroy(port_);
        }
    }

    /**
     * @brief Register arrival and removal notifications before the first snapshot.
     * @return True when both watch registrations are armed.
     */
    bool Start() noexcept {
        port_ = IONotificationPortCreate(kIOMainPortDefault);
        if (!port_) {
            return false;
        }
        mach_port_ = IONotificationPortGetMachPort(port_);
        return MACH_PORT_VALID(mach_port_) && Register(kIOFirstPublishNotification, arrival_) &&
               Register(kIOTerminatedNotification, removal_);
    }

    /**
     * @brief Check for undelivered IOKit notifications without allocating a Mach message buffer.
     * @return True when the port is valid and has no pending notification.
     */
    bool IsUnchanged() const noexcept override {
        mach_port_status_t     status{};
        mach_msg_type_number_t count  = MACH_PORT_RECEIVE_STATUS_COUNT;
        const auto             result = mach_port_get_attributes(
            mach_task_self(),
            mach_port_,
            MACH_PORT_RECEIVE_STATUS,
            reinterpret_cast<mach_port_info_t>(&status),
            &count);
        return result == KERN_SUCCESS && count >= MACH_PORT_RECEIVE_STATUS_COUNT &&
               status.mps_msgcount == 0;
    }

private:

    /**
     * @brief Register one notification and drain its initial iterator to arm it.
     * @param notification IOKit matching notification name.
     * @param iterator Storage for the owning notification iterator.
     * @return True when registration and initial draining succeeded.
     */
    bool Register(const char* notification, io_iterator_t& iterator) noexcept {
        auto matching = IOServiceMatching("IOUSBHostDevice");
        if (!matching) {
            return false;
        }
        const auto result = IOServiceAddMatchingNotification(
            port_, notification, matching, &DeviceChanged, nullptr, &iterator);
        if (result != KERN_SUCCESS) {
            return false;
        }
        while (const auto entry = IOIteratorNext(iterator)) {
            IOObjectRelease(entry);
        }
        return IOIteratorIsValid(iterator);
    }

    /**
     * @brief Owned IOKit notification port and its borrowed Mach receive right.
     */
    IONotificationPortRef port_      = nullptr;
    mach_port_t           mach_port_ = MACH_PORT_NULL;

    /**
     * @brief Armed arrival and removal iterators whose lifetime controls the registrations.
     */
    io_iterator_t arrival_ = IO_OBJECT_NULL;
    io_iterator_t removal_ = IO_OBJECT_NULL;
};

}  // namespace

/**
 * @brief Arm a native IOKit topology watcher, falling back to fresh scans on failure.
 * @return An owning watcher or null.
 * @throws std::bad_alloc If the watcher cannot be allocated.
 */
std::unique_ptr<DiscoveryWatch> WatchDiscovery() {
    auto watch = std::make_unique<MacDiscoveryWatch>();
    if (!watch->Start()) {
        return {};
    }
    return watch;
}

}  // namespace XOS::Usb::Detail
