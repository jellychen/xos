/**
 * @file alarm.cc
 * @brief Sleep on the hardware timer without periodic kernel polling.
 */

#include "kernel/alarm.h"

#include "arch/alarm.h"
#include "arch/entry.h"

namespace XOS::MiniOS::Detail {
namespace {

// Access is serialized by the boot CPU with interrupts masked outside the wait shim.
constinit volatile bool g_waiting = false;

}  // namespace

/**
 * @brief Waits for as many one-shot timer intervals as the architecture needs.
 * @param milliseconds Duration in milliseconds.
 */
void SleepKernel(unsigned milliseconds) noexcept {
    while (milliseconds != 0) {
        g_waiting = true;
        milliseconds -= ArmKernelAlarm(milliseconds);
        // A UART or another device can wake the CPU before the timer expires.
        while (g_waiting) {
            MiniOSWaitForInterrupt();
        }
    }
}

/**
 * @brief Publishes expiration to the foreground kernel waiter.
 * @return True if a kernel wait was armed.
 */
bool CompleteKernelAlarm() noexcept {
    const bool waiting = g_waiting;
    g_waiting          = false;
    return waiting;
}

}  // namespace XOS::MiniOS::Detail
