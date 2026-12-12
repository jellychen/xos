/**
 * @file scheduler.h
 * @brief Native and compatible constants for scheduling policy syscalls.
 */

#ifndef MINIOS_ABI_SCHEDULER_H
#define MINIOS_ABI_SCHEDULER_H

namespace XOS::MiniOS::Abi {

/**
 * @brief Ordinary and fixed-priority round-robin policies, with compatibility ABI values.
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

/**
 * @brief Checks whether a scheduling policy is implemented by the kernel.
 * @param policy Native or compatibility scheduling policy value.
 * @return True for ordinary and round-robin scheduling.
 */
[[nodiscard]] constexpr bool IsSchedulingPolicy(int policy) noexcept {
    return policy == kSchedOther || policy == kSchedRoundRobin;
}

/**
 * @brief Validates a static priority against the selected policy.
 * @param policy Native or compatibility scheduling policy value.
 * @param priority Static priority requested by the caller.
 * @return True when the pair is supported.
 */
[[nodiscard]] constexpr bool IsSchedulingPriority(int policy, int priority) noexcept {
    return (policy == kSchedOther && priority == 0) ||
           (policy == kSchedRoundRobin && priority >= kSchedMinimumPriority &&
            priority <= kSchedMaximumPriority);
}

/**
 * @brief Derives the policy stored implicitly with a kernel thread priority.
 * @param priority Zero for ordinary scheduling or a positive round-robin priority.
 * @return Scheduling policy value.
 */
[[nodiscard]] constexpr int SchedulingPolicy(unsigned priority) noexcept {
    return priority == 0 ? kSchedOther : kSchedRoundRobin;
}

}  // namespace XOS::MiniOS::Abi

#endif
