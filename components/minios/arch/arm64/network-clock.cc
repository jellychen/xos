/**
 * @file network-clock.cc
 * @brief Physical generic timer used by the network stack.
 */

#include "arch/arm64/network-clock.h"

#include "arch/arm-common/virt-interrupt.h"

namespace XOS::MiniOS::Detail {
namespace {

constinit uint64_t g_counter_frequency = 0;
constinit uint64_t g_deadline          = 0;

}  // namespace

/**
 * @brief Reads the counter rate and enables the network timer IRQ.
 */
void InitializeNetworkClock() noexcept {
    asm volatile("mrs %0, cntfrq_el0" : "=r"(g_counter_frequency));
    asm volatile("msr cntp_ctl_el0, xzr; isb" ::: "memory");
    EnableVirtInterrupt(kNetworkTimerIrq);
}

/**
 * @brief Reads the ordered physical counter.
 * @return Instant in counter ticks.
 */
uint64_t NetworkNow() noexcept {
    uint64_t ticks;
    asm volatile("isb; mrs %0, cntpct_el0" : "=r"(ticks));
    return ticks;
}

/**
 * @brief Converts seconds to physical counter ticks.
 * @param seconds Bounded interval in seconds.
 * @return Counter ticks during the interval.
 */
uint64_t NetworkInterval(unsigned seconds) noexcept {
    return g_counter_frequency * seconds;
}

/**
 * @brief Changes the physical compare value only when the deadline has moved.
 * @param deadline Absolute counter ticks or zero for an inactive timer.
 */
void SetNetworkDeadline(uint64_t deadline) noexcept {
    if (deadline == g_deadline) {
        return;
    }
    g_deadline = deadline;
    if (deadline == 0) {
        asm volatile("msr cntp_ctl_el0, xzr; isb" ::: "memory");
        return;
    }
    asm volatile("msr cntp_cval_el0, %0; msr cntp_ctl_el0, %1; isb"
                 :
                 : "r"(deadline), "r"(1ull)
                 : "memory");
}

}  // namespace XOS::MiniOS::Detail
