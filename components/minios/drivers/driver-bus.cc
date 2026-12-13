/**
 * @file driver-bus.cc
 * @brief Ordered matching, exclusive resource claims and dependency retries.
 */

#include "drivers/driver-bus.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Publishes a candidate only after its probe commits.
 * @param device Matching hardware.
 * @param driver Candidate implementation.
 */
void DriverBus::Probe(Device& device, const Driver& driver) noexcept {
    device.probing_          = &driver;
    const ProbeResult result = driver.probe_(device);
    device.probing_          = nullptr;
    if (result == ProbeResult::BOUND) {
        device.owner_ = &driver;
        return;
    }
    device.Release();
    device.deferred_ = result == ProbeResult::DEFER;
}

/**
 * @brief Honors registration order and reserves deferred hardware for its candidate.
 * @param device Unbound instance.
 */
void DriverBus::Bind(Device& device) noexcept {
    device.deferred_ = false;
    for (unsigned i = 0; i < count_; ++i) {
        if (drivers_[i]->id_ == device.resource_.id_) {
            Probe(device, *drivers_[i]);
            if (device.owner_ || device.deferred_) {
                break;
            }
        }
    }
}

/**
 * @brief Checks descriptor identity and offers the driver to existing hardware.
 * @param driver Static descriptor.
 * @return Whether the registration succeeded.
 */
bool DriverBus::Register(const Driver& driver) noexcept {
    if (suspended_ || busy_ || !driver.name_ || !*driver.name_ || !driver.probe_ ||
        count_ == sizeof(drivers_) / sizeof(drivers_[0])) {
        return false;
    }
    for (unsigned i = 0; i < count_; ++i) {
        if (drivers_[i] == &driver) {
            return false;
        }
    }
    busy_              = true;
    drivers_[count_++] = &driver;
    for (Device* device = first_; device; device = device->next_) {
        if (!device->owner_ && !device->deferred_ && device->resource_.id_ == driver.id_) {
            Probe(*device, driver);
        }
    }
    busy_ = false;
    return true;
}

/**
 * @brief Withdraws a driver before offering freed hardware to other drivers.
 * @param driver Original descriptor.
 * @return Whether the driver was removed.
 */
bool DriverBus::Unregister(const Driver& driver) noexcept {
    unsigned index = 0;
    while (index < count_ && drivers_[index] != &driver) {
        ++index;
    }
    if (suspended_ || busy_ || index == count_) {
        return false;
    }
    busy_ = true;
    for (--count_; index < count_; ++index) {
        drivers_[index] = drivers_[index + 1];
    }
    drivers_[count_] = nullptr;
    for (Device* device = first_; device; device = device->next_) {
        if (device->owner_ == &driver ||
            (device->deferred_ && device->resource_.id_ == driver.id_)) {
            device->Release();
            Bind(*device);
        }
    }
    busy_ = false;
    return true;
}

/**
 * @brief Validates exclusive ranges using inclusive ends so the last port remains usable.
 * @param device Stable node supplied by the board.
 * @param resource Proposed resource claims.
 * @return Whether the node joined this bus.
 */
bool DriverBus::Add(Device& device, const DeviceResource& resource) noexcept {
    if (suspended_ || busy_ || device.bus_ || !resource.size_ ||
        resource.size_ - 1 > UINTPTR_MAX - resource.base_) {
        return false;
    }
    Device** tail = &first_;
    while (*tail) {
        const auto& other = (*tail)->resource_;
        if ((other.irq_ == resource.irq_ && resource.irq_ != UINT32_MAX) ||
            (resource.base_ <= other.base_ + (other.size_ - 1) &&
             other.base_ <= resource.base_ + (resource.size_ - 1))) {
            return false;
        }
        tail = &(*tail)->next_;
    }
    busy_            = true;
    device.bus_      = this;
    device.resource_ = resource;
    *tail            = &device;
    Bind(device);
    busy_ = false;
    return true;
}

/**
 * @brief Ends all borrows of an enumerated node.
 * @param device Node to detach.
 * @return Whether this bus owned the node.
 */
bool DriverBus::Remove(Device& device) noexcept {
    if (suspended_ || busy_ || device.bus_ != this) {
        return false;
    }
    busy_         = true;
    Device** link = &first_;
    while (*link != &device) {
        link = &(*link)->next_;
    }
    *link = device.next_;
    device.Release();
    device.next_ = nullptr;
    device.bus_  = nullptr;
    busy_        = false;
    return true;
}

/**
 * @brief Makes one bounded pass over pending devices.
 * @return Number that successfully bound.
 */
unsigned DriverBus::RetryDeferred() noexcept {
    if (suspended_ || busy_) {
        return 0;
    }
    busy_          = true;
    unsigned bound = 0;
    for (Device* device = first_; device; device = device->next_) {
        if (device->deferred_) {
            Bind(*device);
            bound += device->owner_ != nullptr;
        }
    }
    busy_ = false;
    return bound;
}

bool DriverBus::Suspend() noexcept {
    if (busy_ || suspended_) {
        return false;
    }
    busy_ = true;
    for (auto* device = first_; device; device = device->next_) {
        if (device->owner_) {
            device->suspended_owner_ = device->owner_;
            device->Release();
        }
    }
    suspended_ = true;
    busy_      = false;
    return true;
}

bool DriverBus::Resume() noexcept {
    if (busy_ || !suspended_) {
        return false;
    }
    busy_ = true;
    for (auto* device = first_; device; device = device->next_) {
        if (!device->suspended_owner_) {
            continue;
        }
        Probe(*device, *device->suspended_owner_);
        if (!device->owner_) {
            for (auto* restored = first_; restored != device; restored = restored->next_) {
                if (restored->owner_) {
                    restored->Release();
                }
            }
            busy_ = false;
            return false;
        }
    }
    for (auto* device = first_; device; device = device->next_) {
        device->suspended_owner_ = nullptr;
    }
    suspended_ = false;
    busy_      = false;
    return true;
}

}  // namespace XOS::MiniOS::Detail
