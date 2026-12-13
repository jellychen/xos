/**
 * @file alarm.cc
 * @brief Sleep on the hardware timer without periodic kernel polling.
 */

#include "kernel/alarm.h"

#include "arch/alarm.h"
#include "arch/entry.h"
#include "arch/platform.h"
#include "kernel/console.h"

namespace XOS::MiniOS::Detail {

namespace {

/*
 * Access is serialized by the boot CPU with interrupts masked outside the wait shim.
 */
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

        /*
         * A UART or another device can wake the CPU before the timer expires.
         */
        while (g_waiting) {
            MiniOSWaitForInterrupt();
        }
    }
}

bool WaitKernelInput(int milliseconds) noexcept {
    while (!HasConsoleByte()) {
        if (milliseconds == 0) {
            return false;
        }
        g_waiting = true;
        if (milliseconds > 0) {
            milliseconds -= static_cast<int>(ArmKernelAlarm(milliseconds));
        }
        while (g_waiting) {
            ArmConsoleInterrupt();

            /*
             * IRQs are masked until the wait shim. Check again after arming
             * so a byte arriving before the edge cannot be missed.
             */
            if (HasConsoleByte()) {
                g_waiting = false;
                return true;
            }
            MiniOSWaitForInterrupt();
        }
    }
    return true;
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
