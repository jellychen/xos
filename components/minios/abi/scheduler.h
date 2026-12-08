/**
 * @file scheduler.h
 * @brief Native and Linux-compatible constants for scheduling policy syscalls.
 */

#ifndef MINIOS_ABI_SCHEDULER_H
#define MINIOS_ABI_SCHEDULER_H

namespace XOS::MiniOS::Abi {

/**
 * @brief Ordinary and fixed-priority round-robin policies, with Linux ABI values.
 */
constexpr int kSchedOther      = 0;
constexpr int kSchedRoundRobin = 2;

/**
 * @brief Inclusive range of round-robin priorities.
 */
constexpr int kSchedMinimumPriority = 1;
constexpr int kSchedMaximumPriority = 99;

/**
 * @brief User scheduling quantum in nanoseconds.
 */
constexpr unsigned kThreadSliceNanoseconds = 10'000'000;

}  // namespace XOS::MiniOS::Abi

#endif
