/**
 * @file alarm.h
 * @brief Architecture contract for a boot CPU one-shot timer.
 */

#ifndef MINIOS_ARCH_ALARM_H
#define MINIOS_ARCH_ALARM_H

namespace XOS::MiniOS::Detail {

/**
 * @brief Arms one timer interrupt for a foreground kernel wait.
 * @param milliseconds Positive interval, with CPU interrupts masked.
 * @return Scheduled milliseconds, possibly shortened to fit the timer.
 */
[[nodiscard]] unsigned ArmKernelAlarm(unsigned milliseconds) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
