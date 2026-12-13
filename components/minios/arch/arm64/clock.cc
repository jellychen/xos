/**
 * @file clock.cc
 * @brief AArch64 monotonic time, PL031 realtime and multiplexed timer deadlines.
 */

#include "arch/arm64/clock.h"

#include "arch/alarm.h"
#include "arch/arm-common/virt-interrupt.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;

/*
 * QEMU virt maps the PL031 data register at the start of this MMIO region.
 */
constexpr uintptr_t kRtcData = 0x09010000;

constinit uint64_t g_suspended  = 0;
constinit uint64_t g_frequency  = 0;
constinit uint64_t g_epoch      = 0;
constinit uint64_t g_wallEpoch  = 0;
constinit uint64_t g_network    = 0;
constinit uint64_t g_threads    = 0;
constinit uint64_t g_programmed = 0;

/**
 * @brief Programs the earlier nonzero deadline from the scheduler or network.
 */
void ProgramEarliestDeadline() noexcept {
    const uint64_t earliest =
        g_threads != 0 && (g_network == 0 || g_threads < g_network) ? g_threads : g_network;
    if (earliest == g_programmed) {
        return;
    }
    g_programmed = earliest;
    if (earliest == 0) {
        asm volatile("msr cntp_ctl_el0, xzr; isb" ::: "memory");
    } else {
        asm volatile(
            "msr cntp_cval_el0, %0; msr cntp_ctl_el0, %1; isb"
            :
            : "r"(earliest > UINT64_MAX - g_suspended ? UINT64_MAX : earliest + g_suspended),
              "r"(1ull)
            : "memory");
    }
}

}  // namespace

/**
 * @brief Sets the monotonic epoch and routes the physical timer interrupt.
 */
void InitializeClock() noexcept {
    asm volatile("mrs %0, cntfrq_el0" : "=r"(g_frequency));

    /*
     * The RTC supplies whole seconds. Interpolate from a single boot sample
     * instead of losing fractional seconds on every realtime deadline.
     */
    g_wallEpoch = *reinterpret_cast<volatile uint32_t*>(kRtcData);
    g_epoch     = CounterNow();
    AcknowledgeDeadline();
    EnableVirtInterrupt(kDeadlineTimerIrq);
}

/**
 * @brief Reads the ordered physical counter.
 * @return Physical counter instant.
 */
uint64_t CounterNow() noexcept {
    uint64_t ticks;
    asm volatile("isb; mrs %0, cntpct_el0" : "=r"(ticks));
    return ticks - g_suspended;
}

uint64_t SuspendedTicks() noexcept {
    return g_suspended;
}

void ResumeClock(uint64_t start) noexcept {
    /*
     * CPU 0 owns the clock while other CPUs have no outstanding user slices.
     */
    g_suspended += CounterNow() - start;
    AcknowledgeDeadline();
    ProgramEarliestDeadline();
}

/**
 * @brief Converts seconds to physical counter ticks.
 * @param seconds Bounded interval in seconds.
 * @return Ticks in the requested interval.
 */
uint64_t CounterInterval(unsigned seconds) noexcept {
    return g_frequency * seconds;
}

/**
 * @brief Arms the otherwise idle user-slice timer while the kernel shell runs alone.
 * @param milliseconds Requested interval.
 * @return Milliseconds that fit the signed generic timer countdown.
 */
unsigned ArmKernelAlarm(unsigned milliseconds) noexcept {
    const uint64_t ticksPerMillisecond = (g_frequency + 999) / 1000;
    const unsigned limit               = static_cast<unsigned>(INT32_MAX / ticksPerMillisecond);
    const unsigned interval            = milliseconds < limit ? milliseconds : limit;
    asm volatile("msr cntv_tval_el0, %0; msr cntv_ctl_el0, %1; isb"
                 :
                 : "r"(interval * ticksPerMillisecond), "r"(1ull)
                 : "memory");
    return interval;
}

/**
 * @brief Exposes the boot-relative counter and the RTC-anchored wall clock.
 * @param clock Selected POSIX clock.
 * @param resolution True to read the reported granularity.
 * @param result Clock result.
 * @return True for a supported clock.
 */
bool ReadClock(int clock, bool resolution, TimeValue& result) noexcept {
    if (clock != kClockRealtime && clock != kClockMonotonic && clock != kClockBoottime) {
        return false;
    }
    if (resolution) {
        const uint64_t tick = (kNanosecondsPerSecond + g_frequency - 1) / g_frequency;
        result              = {
            static_cast<int64_t>(tick / kNanosecondsPerSecond),
            static_cast<int64_t>(tick % kNanosecondsPerSecond)};
    } else {
        const uint64_t elapsed =
            CounterNow() - g_epoch + (clock == kClockMonotonic ? 0 : g_suspended);
        result = {
            static_cast<int64_t>(
                elapsed / g_frequency + (clock == kClockRealtime ? g_wallEpoch : 0)),
            static_cast<int64_t>(elapsed % g_frequency * kNanosecondsPerSecond / g_frequency)};
    }
    return true;
}

/**
 * @brief Calculates a deadline without truncating a requested nanosecond interval.
 * @param time Checked, nonnegative time value.
 * @param absolute True for absolute clock-monotonic coordinates.
 * @param deadline Resulting counter deadline.
 * @return True if the arithmetic fits the hardware counter.
 */
bool ClockDeadline(const TimeValue& time, bool absolute, uint64_t& deadline) noexcept {
    const uint64_t base = absolute ? g_epoch : CounterNow();
    const uint64_t fractional =
        (static_cast<uint64_t>(time.nanoseconds_) * g_frequency + kNanosecondsPerSecond - 1) /
        kNanosecondsPerSecond;
    uint64_t whole;
    uint64_t interval;
    return !__builtin_mul_overflow(static_cast<uint64_t>(time.seconds_), g_frequency, &whole) &&
           !__builtin_add_overflow(whole, fractional, &interval) &&
           !__builtin_add_overflow(base, interval, &deadline);
}

/**
 * @brief Publishes the next network deadline without cancelling waiting threads.
 * @param deadline Absolute counter tick or zero.
 */
void SetNetworkDeadline(uint64_t deadline) noexcept {
    g_network = deadline;
    ProgramEarliestDeadline();
}

/**
 * @brief Publishes the next application timeout without cancelling network wakeups.
 * @param deadline Absolute counter tick or zero.
 */
void SetThreadDeadline(uint64_t deadline) noexcept {
    g_threads = deadline;
    ProgramEarliestDeadline();
}

/**
 * @brief Deasserts the physical IRQ so foreground handlers can process expired deadlines.
 */
void AcknowledgeDeadline() noexcept {
    g_programmed = 0;
    asm volatile("msr cntp_ctl_el0, xzr; isb" ::: "memory");
}

}  // namespace XOS::MiniOS::Detail
