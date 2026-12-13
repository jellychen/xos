/**
 * @file alarm.h
 * @brief Interrupt-driven foreground kernel waits.
 */

#ifndef MINIOS_KERNEL_ALARM_H
#define MINIOS_KERNEL_ALARM_H

namespace XOS::MiniOS::Detail {

/**
 * @brief Idles the boot CPU until the requested time has elapsed.
 * @param milliseconds Interval to wait, possibly zero.
 * @pre The boot CPU is outside the user process scheduler.
 */
void SleepKernel(unsigned milliseconds) noexcept;

/**
 * @brief Waits for UART input or a timeout. A negative duration has no deadline.
 */
[[nodiscard]] bool WaitKernelInput(int milliseconds) noexcept;

/**
 * @brief Completes a foreground wait after the architecture acknowledges its timer.
 * @return True if the timer belonged to a waiting kernel caller.
 */
bool CompleteKernelAlarm() noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
