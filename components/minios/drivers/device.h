/**
 * @file device.h
 * @brief Board-owned hardware descriptions and per-binding managed state.
 */

#ifndef MINIOS_DRIVERS_DEVICE_H
#define MINIOS_DRIVERS_DEVICE_H

#include "drivers/driver.h"

#include <stddef.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief One exclusive bus address range and its interrupt wiring.
 */
struct DeviceResource {
    /**
     * @brief Bus-specific device identifier.
     */
    uint32_t id_;

    /**
     * @brief Dedicated interrupt line or UINT32_MAX for polling.
     */
    uint32_t irq_;

    /**
     * @brief First mapped byte or I/O port.
     */
    uintptr_t base_;

    /**
     * @brief Nonzero extent in bus address units.
     */
    size_t size_;

    /**
     * @brief Optional board parameter such as a UART clock divisor.
     */
    uint32_t config_ = 0;
};

/**
 * @brief Stable, noncopyable storage borrowed until the device is removed.
 */
class Device {
public:

    /**
     * @brief Starts unregistered without acquiring any resources.
     */
    constexpr Device() noexcept = default;

    /**
     * @brief Intrusive links require a stable address.
     */
    Device(const Device&) = delete;

    /**
     * @brief Never alias a live resource stack.
     */
    Device& operator=(const Device&) = delete;

    /**
     * @brief Returns the bus description.
     * @return Borrowed resource valid through removal.
     */
    [[nodiscard]] const DeviceResource& Resource() const noexcept {
        return resource_;
    }

    /**
     * @brief Returns the successfully probed driver.
     * @return Null during probe, cleanup and while unbound.
     */
    [[nodiscard]] const Driver* Owner() const noexcept {
        return owner_;
    }

    /**
     * @brief Identifies the current candidate for shared probe adapters.
     * @return Borrowed descriptor during probe only, null otherwise.
     */
    [[nodiscard]] const Driver* Candidate() const noexcept {
        return probing_;
    }

    /**
     * @brief Reports whether a dependency blocked binding.
     * @return True until the next probe or removal.
     */
    [[nodiscard]] bool Deferred() const noexcept {
        return deferred_;
    }

    /**
     * @brief Returns the next enumerated device.
     * @return Borrowed pointer or null at the end of the bus.
     */
    [[nodiscard]] const Device* Next() const noexcept {
        return next_;
    }

    /**
     * @brief Associates driver-private storage with this probe.
     * @param data Borrowed storage valid through the last cleanup action.
     */
    void SetData(void* data) noexcept {
        data_ = data;
    }

    /**
     * @brief Looks up private instance state.
     * @return The probe's pointer, cleared automatically after rollback.
     */
    [[nodiscard]] void* Data() const noexcept {
        return data_;
    }

    /**
     * @brief Pushes a cleanup action during probe.
     * @param release Non-null action, called in reverse order on failure or detach.
     * @return False on misuse or exhaustion. The caller still owns the resource then.
     */
    [[nodiscard]] bool Manage(void (*release)(Device&) noexcept) noexcept;

    /**
     * @brief Delivers an interrupt to the current binding only.
     * @return True if a handler ran.
     */
    bool Dispatch() noexcept;

private:

    friend class DriverBus;

    /**
     * @brief Board resource retained for the entire registration.
     */
    DeviceResource resource_{};

    /**
     * @brief Bus owning the registration, null while the device is detached.
     */
    class DriverBus* bus_ = nullptr;

    /**
     * @brief Next device enumerated on this bus.
     */
    Device* next_ = nullptr;

    /**
     * @brief Driver published after a successful probe, null while unbound.
     */
    const Driver* owner_ = nullptr;

    /*
     * Retain the original binding while the hardware is reset and DMA is stopped.
     */

    /**
     * @brief Binding retained while the device is suspended.
     */
    const Driver* suspended_owner_ = nullptr;

    /**
     * @brief Opaque driver state valid for the current binding.
     */
    void* data_ = nullptr;

    /**
     * @brief Inline cleanup stack, active depth and lifecycle guards.
     */
    void (*actions_[3])(Device&) noexcept {};

    /**
     * @brief Number of pending managed cleanup actions.
     */
    unsigned depth_ = 0;

    /**
     * @brief Candidate driver during probe, null outside a probe.
     */
    const Driver* probing_ = nullptr;

    /**
     * @brief Whether binding must be retried after dependencies appear.
     */
    bool deferred_ = false;

    /**
     * @brief Unpublishes first, quiesces a bound driver and unwinds all actions.
     */
    void Release() noexcept;
};

}  // namespace XOS::MiniOS::Detail

#endif
