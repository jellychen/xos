/**
 * @file device.cc
 * @brief Per-device IRQ routing and transactional resource release.
 */

#include "drivers/device.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Records one cleanup while a driver is probing.
 * @param release Action borrowing this instance.
 * @return Whether the action was recorded.
 */
bool Device::Manage(void (*release)(Device&) noexcept) noexcept {
    if (!probing_ || !release || depth_ == sizeof(actions_) / sizeof(actions_[0])) {
        return false;
    }
    actions_[depth_++] = release;
    return true;
}

/**
 * @brief Skips unbound devices and polling drivers.
 * @return Whether a handler ran.
 */
bool Device::Dispatch() noexcept {
    if (!owner_ || !owner_->interrupt_) {
        return false;
    }
    owner_->interrupt_(*this);
    return true;
}

/**
 * @brief Stops delivery before driver removal and rolls back even partially completed probes.
 */
void Device::Release() noexcept {
    const Driver* driver = owner_;
    owner_               = nullptr;
    deferred_            = false;
    if (driver && driver->remove_) {
        driver->remove_(*this);
    }
    while (depth_) {
        actions_[--depth_](*this);
    }
    data_ = nullptr;
}

}  // namespace XOS::MiniOS::Detail
