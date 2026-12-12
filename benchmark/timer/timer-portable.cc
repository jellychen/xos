/**
 * @file timer-portable.cc
 * @brief Checks caller-driven timers on targets without native test threads or exceptions.
 */

#include "common/timer/timer.h"

#include <cstdint>
#include <memory>
#include <utility>

namespace {

using XOS::Common::Timer;

/**
 * @brief Synthetic monotonic clock advanced only by the caller.
 */
std::uint64_t now = 0;

/**
 * @brief Exercise reentry and move-only captures without a system clock.
 * @param backend Deadline queue to test.
 * @return True if both invocations and their handles have the expected lifetime.
 */
bool TestCustomClock(Timer::Backend backend) {
    now = 0;
    Timer         timer(backend, []() noexcept { return now; });
    Timer::Handle interval;
    Timer::Handle child;
    int           result = 0;
    interval             = timer.SetInterval(
        [&, value = std::make_unique<int>(42)] {
            if (timer.Cancel(interval) && !timer.IsValid(interval)) {
                child = timer.SetTimeout([&, copy = *value] { result = copy; });
            }
        },
        17);
    if (!interval || timer.NextDelay() != 17 || timer.Tick() != 0) {
        return false;
    }

    now = 17;
    if (timer.Tick() != 1 || !child || timer.NextDelay() != 0 || result != 0) {
        return false;
    }
    return timer.Tick() == 1 && result == 42 && timer.NextDelay() == Timer::NO_WAKEUP;
}

}  // namespace

/**
 * @brief Check the system capability and the independent caller-provided clock path.
 * @return Zero on success, or the number of the failing contract.
 */
int main() {
    Timer      timer;
    int        calls   = 0;
    const auto handle  = timer.SetTimeout([&] { ++calls; });
    const auto support = Timer::IsCurrentSystemSupported();
#ifdef COMMON_TIMER_NO_STEADY_CLOCK
    if (support != XOS::SystemSupport::UNSUPPORTED) {
        return 1;
    }
#endif
    if (support == XOS::SystemSupport::UNSUPPORTED) {
        if (handle || timer.Tick() != 0 || timer.Size() != 0 ||
            timer.NextDelay() != Timer::NO_WAKEUP) {
            return 2;
        }
    } else if (!handle || timer.Tick() != 1 || calls != 1) {
        return 3;
    }
    return TestCustomClock(Timer::Backend::HEAP) && TestCustomClock(Timer::Backend::WHEEL) ? 0 : 4;
}
