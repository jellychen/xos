/**
 * @file event-bus-bench.cc
 * @brief Measures subscriber dispatch, registration churn, and concurrent publishing.
 */

#include "components/subscriber/event-bus.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#if defined(__STDCPP_THREADS__) && (!defined(__wasm__) || defined(__wasm_atomics__))
#include <thread>
#endif

namespace {

using XOS::Subscriber::EventBus;
using XOS::Subscriber::Subscription;

/**
 * @brief Monotonic clock used for the elapsed time of each workload.
 */
using Clock = std::chrono::steady_clock;

/**
 * @brief Fail a workload when the delivery count does not match the expected one.
 * @param actual Number of deliveries observed.
 * @param expected Number required by the workload.
 */
void CheckCount(std::uint64_t actual, std::uint64_t expected) {
    if (actual != expected) {
        std::fprintf(stderr, "Incorrect delivery count\n");
        std::exit(EXIT_FAILURE);
    }
}

/**
 * @brief Print the cost of a workload in nanoseconds per operation.
 * @param name Workload identifier.
 * @param start Time before the measured work started.
 * @param operations Number of measured operations.
 */
void Report(const char* name, Clock::time_point start, std::size_t operations) {
    // Convert before dividing to preserve subnanosecond precision in the report.
    const std::chrono::duration<double, std::nano> elapsed = Clock::now() - start;
    std::printf("%s %.2f\n", name, elapsed.count() / static_cast<double>(operations));
}

/**
 * @brief Measure synchronous dispatch with stable fan-out.
 * @param count Number of listeners registered for each event.
 */
void MeasurePublish(std::size_t count) {
    EventBus                  bus;
    std::vector<Subscription> subscriptions;
    std::uint64_t             received    = 0;
    constexpr std::size_t     kOperations = 400000;

    // Register listeners before timing and warm up the same dispatch path.
    subscriptions.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        subscriptions.push_back(bus.Subscribe<int>([&](int value) { received += value; }));
    }
    bus.Publish(1);
    received         = 0;
    const auto start = Clock::now();
    for (std::size_t index = 0; index < kOperations; ++index) {
        bus.Publish(1);
    }
    char name[24];
    std::snprintf(name, sizeof(name), "publish-%zu", count);
    Report(name, start, kOperations);
    CheckCount(received, kOperations * count);
}

/**
 * @brief Measure owned posting alone and in one reentrant event chain.
 */
void MeasurePost() {
    EventBus              bus;
    std::uint64_t         received    = 0;
    constexpr std::size_t kOperations = 100000;

    // Each positive event creates exactly one successor in the chain.
    auto token = bus.Subscribe<std::size_t>([&](std::size_t remaining) {
        ++received;
        if (remaining != 0) {
            bus.Post(remaining - 1);
        }
    });
    auto start = Clock::now();
    for (std::size_t index = 0; index < kOperations; ++index) {
        bus.Post(std::size_t{0});
    }
    Report("post-single", start, kOperations);
    CheckCount(received, kOperations);

    received = 0;
    start    = Clock::now();
    bus.Post(kOperations - 1);
    Report("post-chain", start, kOperations);
    CheckCount(received, kOperations);
}

/**
 * @brief Measure a registration, a publish, and a removal per iteration.
 * @param stableCount Number of persistent listeners sharing the event type.
 */
void MeasureChurn(std::size_t stableCount) {
    EventBus                  bus;
    std::vector<Subscription> subscriptions;
    std::uint64_t             received    = 0;
    constexpr std::size_t     kOperations = 120000;
    for (std::size_t index = 0; index < stableCount; ++index) {
        subscriptions.push_back(bus.Subscribe<int>([&](int) { ++received; }));
    }

    // Destroy the temporary token on each iteration so the next publish sees a fresh list.
    const auto start = Clock::now();
    for (std::size_t index = 0; index < kOperations; ++index) {
        auto token = bus.Subscribe<int>([&](int) { ++received; });
        bus.Publish(0);
    }
    char name[24];
    std::snprintf(name, sizeof(name), "churn-%zu", stableCount);
    Report(name, start, kOperations);
    CheckCount(received, kOperations * (stableCount + 1));
}

#if defined(__STDCPP_THREADS__) && (!defined(__wasm__) || defined(__wasm_atomics__))
/**
 * @brief Measure concurrent publishing without contention in the user callback.
 */
void MeasureConcurrent() {
    EventBus              bus;
    constexpr std::size_t kThreads    = 4;
    constexpr std::size_t kOperations = 100000;

    // Each event points to storage only its publishing thread changes.
    auto token = bus.Subscribe<std::uint64_t*>([](std::uint64_t* value) { ++*value; });
    std::array<std::thread, kThreads> workers;
    const auto                        start = Clock::now();
    for (auto& worker : workers) {
        worker = std::thread([&] {
            std::uint64_t received = 0;
            for (std::size_t index = 0; index < kOperations; ++index) {
                bus.Publish(&received);
            }
            CheckCount(received, kOperations);
        });
    }
    for (auto& worker : workers) {
        worker.join();
    }
    Report("publish-4-threads", start, kThreads * kOperations);
}
#endif

}  // namespace

/**
 * @brief Run the subscriber workloads once.
 * @return Zero when all workloads deliver the expected events.
 */
int main() {
    MeasurePublish(0);
    MeasurePublish(1);
    MeasurePublish(8);
    MeasurePublish(64);
    MeasurePost();
    MeasureChurn(0);
    MeasureChurn(8);
    MeasureChurn(64);
#if defined(__STDCPP_THREADS__) && (!defined(__wasm__) || defined(__wasm_atomics__))
    MeasureConcurrent();
#endif
    return 0;
}
