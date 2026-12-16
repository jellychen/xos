/**
 * @file wait.cc
 * @brief Provide Linux process wakeups.
 */

#include "../region.h"
#include "../target.h"

#if defined(XOS_SME_POSIX) && defined(__linux__)

#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace XOS::Sme::Detail {

/**
 * @brief Match the raw futex syscall's time ABI even with a time64 libc on 32-bit Linux.
 */
#if defined(SYS_futex)
constexpr long kFutex = SYS_futex;
using TimeField       = long;
#else
constexpr long kFutex = SYS_futex_time64;
using TimeField       = std::int64_t;
#endif

/**
 * @brief Wait while a shared sequence is unchanged. Callers always recheck their predicate.
 * @param epoch Shared notification word.
 * @param expected Snapshot observed before releasing the guard.
 * @param budget Positive relative budget for one sleep.
 */
void Region::Wait(std::uint32_t& epoch, std::uint32_t expected, Timeout budget) noexcept {
    /*
     * The caller caps each sleep at ten milliseconds. The kernel takes a pair
     * of seconds and nanoseconds. Separate processes require a shared futex key.
     */
    const TimeField interval[]{0, static_cast<TimeField>(budget.count())};
    syscall(kFutex, &epoch, FUTEX_WAIT, expected, interval, nullptr, 0);
}

/**
 * @brief Wake processes waiting on a shared sequence.
 * @param epoch Shared notification word updated before this call.
 */
void Region::Wake(std::uint32_t& epoch) noexcept {
    syscall(kFutex, &epoch, FUTEX_WAKE, 0x7fffffff, nullptr, nullptr, 0);
}

}  // namespace XOS::Sme::Detail
#endif
