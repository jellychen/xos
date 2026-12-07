/**
 * @file timer-benchmark.cc
 * @brief Measures registration and bounded dispatch with ten million live timers.
 */

#include "common/timer/timer.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string_view>
#include <vector>

#if defined(__APPLE__) || defined(__linux__)
#include <sys/resource.h>
#endif

namespace {

using XOS::Common::Timer;

/**
 * @brief Default load and the number of registrations sharing the first burst deadline.
 */
constexpr std::size_t kTimerCount = 10'000'000;
constexpr std::size_t kBurst      = 1'000'000;

/**
 * @brief Millisecond value supplied to the scheduler under load.
 */
std::uint64_t now = 0;

/**
 * @brief Return the synthetic clock timestamp.
 * @return Milliseconds on the synthetic event loop.
 */
std::uint64_t ReadTime() noexcept {
    return now;
}

}  // namespace

/**
 * @brief Measure one backend per process so peak memory can be compared independently.
 * @param argc Number of arguments including the executable name.
 * @param argv Executable and selected backend, heap or wheel.
 * @return Zero after dispatching all registrations or nonzero on failure.
 */
int main(int argc, char** argv) {
    if (argc != 2 ||
        (std::string_view(argv[1]) != "heap" && std::string_view(argv[1]) != "wheel")) {
        std::fprintf(stderr, "usage: timer_benchmark heap|wheel\n");
        return 1;
    }

    using Clock  = std::chrono::steady_clock;
    using Micros = std::chrono::duration<double, std::micro>;
    const auto backend =
        std::string_view(argv[1]) == "heap" ? Timer::Backend::HEAP : Timer::Backend::WHEEL;
    Timer               timer(backend, ReadTime);
    std::size_t         invoked = 0;
    std::vector<double> tickTimes;
    tickTimes.reserve(100'000);

    // Register a burst at a non-aligned deadline, then spread the other timers across 4 seconds.
    const auto beforeAdd = Clock::now();
    for (std::size_t i = 0; i < kTimerCount; ++i) {
        const auto delay  = i < kBurst ? 4099 : 4100 + (i * 977) % 4096;
        const auto handle = timer.SetTimeout([&] { ++invoked; }, static_cast<std::int64_t>(delay));
        if (!handle) {
            return 2;
        }
    }
    const auto afterAdd = Clock::now();
    if (timer.Size() != kTimerCount || timer.NextDelay() != 4099) {
        return 3;
    }

    // Make the whole population overdue to measure the largest queue-processing backlog.
    now = 9000;
    while (timer.Size() != 0) {
        if (timer.NextDelay() != 0) {
            return 4;
        }
        const auto start = Clock::now();
        if (timer.Tick() > 256) {
            return 5;
        }
        tickTimes.push_back(Micros(Clock::now() - start).count());
    }

    const auto afterDrain = Clock::now();
    std::sort(tickTimes.begin(), tickTimes.end());
    std::printf(
        "%s count=%zu register_ms=%.1f drain_ms=%.1f ticks=%zu p99_tick_us=%.1f max_tick_us=%.1f\n",
        argv[1],
        invoked,
        Micros(afterAdd - beforeAdd).count() / 1000,
        Micros(afterDrain - afterAdd).count() / 1000,
        tickTimes.size(),
        tickTimes[tickTimes.size() * 99 / 100],
        tickTimes.back());
#if defined(__APPLE__) || defined(__linux__)
    // macOS reports bytes and Linux reports kibibytes for ru_maxrss.
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) == 0) {
#if defined(__APPLE__)
        constexpr double kUnitsPerMib = 1024.0 * 1024.0;
#else
        constexpr double kUnitsPerMib = 1024.0;
#endif
        std::printf(
            "%s peak_rss_mib=%.1f\n", argv[1], static_cast<double>(usage.ru_maxrss) / kUnitsPerMib);
    }
#endif
    return invoked == kTimerCount && timer.NextDelay() == Timer::NO_WAKEUP ? 0 : 6;
}
