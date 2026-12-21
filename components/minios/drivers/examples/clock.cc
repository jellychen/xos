/**
 * @file clock.cc
 * @brief Read the Arm board clock through one synchronous driver command.
 */

#include "drivers/platform.h"

namespace {

/**
 * @brief Each bound clock owns one view of the PL031 counter.
 */
struct Clock {
    /**
     * @brief Device operations valid until this instance is destroyed.
     */
    XOS::MiniOS::DriverDevice device_;

    /**
     * @brief Counter register resolved during probe.
     */
    volatile u32* counter_ = nullptr;

    /**
     * @brief Claims only a window large enough for the counter.
     */
    int Probe() noexcept {
        counter_ = device_.Map(sizeof(u32));
        return counter_ ? 0 : -ENODEV;
    }

    /**
     * @brief Operation zero reads the elapsed seconds without changing the clock.
     */
    int Command(u32 operation, u32, u32& reply) noexcept {
        if (operation) {
            return -EOPNOTSUPP;
        }
        reply = device_.Read(counter_);
        return 0;
    }
};

}  // namespace

MINIOS_DRIVER(Clock, "pl031");
