/**
 * @file foreground-clock.cc
 * @brief Extend native counters and translate timestamps without hosted arithmetic helpers.
 */

#include "process/foreground-clock.h"

#include "abi/syscall.h"
#include "abi/time.h"
#include "arch/foreground-clock.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;

constinit uint32_t g_frequency = 0;
constinit uint64_t g_start     = 0;
constinit uint64_t g_epoch     = 0;

#if defined(__mips__) || defined(MINIOS_ARM_VERSATILE)
constinit uint64_t g_extended = 0;
#endif

/**
 * @brief Extends the low hardware word on boards without a 64-bit counter.
 * @return Elapsed counter ticks since initialization.
 */
uint64_t Elapsed() noexcept {
    const uint64_t current = BoardCounter();
#if defined(__mips__) || defined(MINIOS_ARM_VERSATILE)
    g_extended += static_cast<uint32_t>(current - g_start - g_extended);
    return g_extended;
#else
    return current - g_start;
#endif
}

}  // namespace

/**
 * @brief Divides a wide duration by a positive frequency on freestanding 32-bit CPUs.
 * @param value Unsigned duration.
 * @param divisor Frequency or scale no greater than one billion.
 * @return Integer quotient rounded down.
 */
uint64_t DivideDuration(uint64_t value, uint32_t divisor) noexcept {
#if UINTPTR_MAX == UINT64_MAX
    return value / divisor;
#else
    uint64_t result    = 0;
    uint32_t remainder = 0;
    for (unsigned i = 0; i < 64; ++i) {
        remainder = (remainder << 1) | static_cast<uint32_t>(value >> 63);
        value <<= 1;
        result <<= 1;
        if (remainder >= divisor) {
            remainder -= divisor;
            ++result;
        }
    }
    return result;
#endif
}

/**
 * @brief Uses the calendar to recover whole wraps across long console waits.
 */
void RefreshForegroundClock() noexcept {
    if (!g_frequency) {
        g_frequency = StartBoardCounter();
        g_epoch     = BoardEpoch();
        g_start     = BoardCounter();
        return;
    }
#if defined(__mips__) || defined(MINIOS_ARM_VERSATILE)
    const uint64_t wall  = BoardEpoch();
    const uint64_t ticks = Elapsed();
    if (g_epoch && wall > g_epoch) {
        const uint64_t estimate = (wall - g_epoch) * g_frequency;
        if (estimate > ticks) {
            g_extended += (estimate - ticks + (uint64_t{1} << 31)) & ~uint64_t{UINT32_MAX};
        }
    }
#endif
}

/**
 * @brief Converts ticks without multiplying an unbounded uptime by a billion.
 * @return Elapsed nanoseconds rounded down.
 */
uint64_t ForegroundNow() noexcept {
    const uint64_t ticks = Elapsed();
    switch (g_frequency) {
    case 0:         return 0;
    case 1000000:   return ticks * 1000;
    case 62500000:  return ticks * 16;
    case 100000000: return ticks * 10;
    case 160000000: return (ticks >> 2) * 25 + ((ticks & 3) * 25 >> 2);
    default:        {
        const auto seconds  = DivideDuration(ticks, g_frequency);
        const auto fraction = ticks - seconds * g_frequency;
        return seconds * kNanosecondsPerSecond +
               DivideDuration(fraction * kNanosecondsPerSecond, g_frequency);
    }
    }
}

/**
 * @brief Converts the clock reading to the caller's native long fields.
 * @param clock Native clock ID.
 * @param resolution Selects the counter period rounded up to a nanosecond.
 * @param output Timestamp written only on success.
 * @return Zero or negative errno.
 */
int ForegroundTime(uintptr_t clock, bool resolution, timespec& output) noexcept {
    if (clock != kClockRealtime && clock != kClockMonotonic && clock != kClockBoottime) {
        return -kInvalid;
    }
    if (!g_frequency || (clock == kClockRealtime && !g_epoch)) {
        return -kNotImplemented;
    }
    if (resolution) {
        output = {
            0,
            static_cast<long>(
                DivideDuration(kNanosecondsPerSecond + g_frequency - 1, g_frequency))};
        return 0;
    }
    const auto now     = ForegroundNow();
    const auto whole   = DivideDuration(now, kNanosecondsPerSecond);
    const auto seconds = whole + (clock == kClockRealtime ? g_epoch : 0);
    if (seconds > __LONG_MAX__) {
        return -kOverflow;
    }
    output = {static_cast<long>(seconds), static_cast<long>(now - whole * kNanosecondsPerSecond)};
    return 0;
}

/**
 * @brief Normalizes both supported clocks to a single deadline domain.
 * @param clock Native clock ID.
 * @param flags Zero or the absolute time flag.
 * @param request Validated user copy of the duration or target.
 * @param deadline Receives an absolute monotonic instant or zero if due.
 * @return Zero or negative errno.
 */
int ForegroundDeadline(
    uintptr_t       clock,
    uintptr_t       flags,
    const timespec& request,
    uint64_t&       deadline) noexcept {
    if ((clock != kClockRealtime && clock != kClockMonotonic) ||
        (flags && flags != kTimerAbsolute) || request.tv_sec < 0 || request.tv_nsec < 0 ||
        request.tv_nsec >= 1000000000L) {
        return -kInvalid;
    }
    if (!g_frequency || (clock == kClockRealtime && !g_epoch)) {
        return -kNotImplemented;
    }
    uint64_t seconds = request.tv_sec;
    if (flags && clock == kClockRealtime) {
        if (seconds < g_epoch) {
            deadline = 0;
            return 0;
        }
        seconds -= g_epoch;
    }
    const uint64_t now  = ForegroundNow();
    const uint64_t base = flags ? 0 : now;
    if (seconds > UINT64_MAX / kNanosecondsPerSecond) {
        return -kOverflow;
    }
    const uint64_t offset = seconds * kNanosecondsPerSecond;
    if (offset > UINT64_MAX - base ||
        static_cast<uint64_t>(request.tv_nsec) > UINT64_MAX - base - offset) {
        return -kOverflow;
    }
    const uint64_t end = base + offset + request.tv_nsec;
    deadline           = end > now ? end : 0;
    return 0;
}

}  // namespace XOS::MiniOS::Detail
