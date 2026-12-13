/**
 * @file driver-bus.h
 * @brief Allocation-free device matching and serialized binding on CPU 0.
 */

#ifndef MINIOS_DRIVERS_DRIVER_BUS_H
#define MINIOS_DRIVERS_DRIVER_BUS_H

#include "drivers/device.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief One address and IRQ domain. Call mutations with local IRQs masked and consumers idle.
 * @details Devices and immutable drivers are borrowed. Callbacks may not mutate the same bus.
 */
class DriverBus {
public:

    /**
     * @brief Creates an empty registry suitable for early boot.
     */
    constexpr DriverBus() noexcept = default;

    /**
     * @brief Registered devices refer to the original registry.
     */
    DriverBus(const DriverBus&) = delete;

    /**
     * @brief Ownership links cannot be copied.
     */
    DriverBus& operator=(const DriverBus&) = delete;

    /**
     * @brief Registers a driver and probes matching unbound hardware.
     * @param driver Borrowed descriptor with stable storage.
     * @return False for invalid or duplicate descriptors, reentry or a full table.
     */
    [[nodiscard]] bool Register(const Driver& driver) noexcept;

    /**
     * @brief Withdraws a driver and tries remaining candidates on affected devices.
     * @param driver Original registered descriptor.
     * @return False for reentry or an unknown descriptor.
     */
    [[nodiscard]] bool Unregister(const Driver& driver) noexcept;

    /**
     * @brief Enumerates a device and tries matching drivers in registration order.
     * @param device Caller-owned stable storage.
     * @param resource Hardware description copied into the device.
     * @return True on enumeration even if no driver accepted the hardware.
     */
    [[nodiscard]] bool Add(Device& device, const DeviceResource& resource) noexcept;

    /**
     * @brief Quiesces a device and returns its storage to the caller.
     * @param device Device previously enumerated on this bus.
     * @return True if removed.
     */
    [[nodiscard]] bool Remove(Device& device) noexcept;

    /**
     * @brief Retries pending dependencies once without spinning.
     * @return Count of new bindings.
     */
    unsigned RetryDeferred() noexcept;

    /**
     * @brief Quiesce every binding while retaining enumeration and resource claims.
     */
    [[nodiscard]] bool Suspend() noexcept;

    /**
     * @brief Reprobe all bindings atomically. A failed attempt stays suspended for retry.
     */
    [[nodiscard]] bool Resume() noexcept;

    /**
     * @brief True after successful quiescence and until every binding resumes.
     */
    [[nodiscard]] bool Suspended() const noexcept {
        return suspended_;
    }

    /**
     * @brief Starts read-only enumeration in discovery order.
     * @return Borrowed head or null for an empty bus.
     */
    [[nodiscard]] const Device* First() const noexcept {
        return first_;
    }

private:

    /**
     * @brief Stable descriptors in probe priority order.
     */
    const Driver* drivers_[8]{};

    /**
     * @brief Intrusive device list, registration count and recursion guard.
     */
    Device* first_ = nullptr;

    /**
     * @brief Number of registered drivers.
     */
    unsigned count_ = 0;

    /**
     * @brief Guards against reentrant bus mutations.
     */
    bool busy_ = false;

    /**
     * @brief Whether the bus is in its suspended state.
     */
    bool suspended_ = false;

    /**
     * @brief Attempts one candidate and rolls back partial state on failure.
     * @param device Unbound device.
     * @param driver Matching driver.
     */
    void Probe(Device& device, const Driver& driver) noexcept;

    /**
     * @brief Tries drivers until a candidate binds or defers.
     * @param device Unbound device on this bus.
     */
    void Bind(Device& device) noexcept;
};

}  // namespace XOS::MiniOS::Detail

#endif
