/**
 * @file driver.h
 * @brief Built-in driver contracts shared by platform and enumerated buses.
 */

#ifndef MINIOS_DRIVERS_DRIVER_H
#define MINIOS_DRIVERS_DRIVER_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

class Device;

/**
 * @brief Outcome of a synchronous probe on the boot CPU.
 */
enum class ProbeResult : uint8_t {
    /**
     * @brief Continue with another matching driver after rollback.
     */
    REJECT,

    /**
     * @brief Retry this device when its dependency is ready.
     */
    DEFER,

    /**
     * @brief Publish the binding and allow IRQ delivery.
     */
    BOUND
};

/**
 * @brief Static implementation borrowed by a bus until unregistration.
 */
struct Driver {
    /**
     * @brief Stable diagnostic name, valid for the entire registration.
     */
    const char* name_;

    /**
     * @brief Hardware identifier in the owning bus's namespace.
     */
    uint32_t id_;

    /**
     * @brief Initialize one instance with IRQs masked, registering cleanup before publication.
     */
    ProbeResult (*probe_)(Device&) noexcept;

    /**
     * @brief Optional quiesce hook called only for successful bindings before cleanup.
     */
    void (*remove_)(Device&) noexcept = nullptr;

    /**
     * @brief Optional nonblocking IRQ handler called before controller completion.
     */
    void (*interrupt_)(Device&) noexcept = nullptr;
};

}  // namespace XOS::MiniOS::Detail

#endif
