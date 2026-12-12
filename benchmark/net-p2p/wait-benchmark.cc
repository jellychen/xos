/**
 * @file wait-benchmark.cc
 * @brief Measures idle socket polling and cross-thread cancellation on loopback.
 */

#include <net-p2p/endpoint.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <future>
#include <iostream>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <vector>

namespace {

using namespace std::chrono;
using XOS::NetP2p::Endpoint;
using XOS::NetP2p::EndpointOptions;

// Each sample uses its own endpoint and stop source.
constexpr int  kSamples  = 32;
constexpr auto kIdleTime = 250ms;

/**
 * @brief Counts returns from Poll while a bound endpoint has no network traffic.
 * @param options Loopback binding and accepted ALPN.
 * @return Number of poll wakeups in the fixed idle interval.
 */
int CountWakeups(const EndpointOptions& options) {
    Endpoint   endpoint(options);
    const auto deadline = steady_clock::now() + kIdleTime;
    int        wakeups  = 0;
    for (auto now = steady_clock::now(); now < deadline; now = steady_clock::now()) {
        endpoint.Poll(ceil<milliseconds>(deadline - now));
        ++wakeups;
    }
    return wakeups;
}

/**
 * @brief Measures how quickly a blocked accept reports a stop request.
 * @param options Loopback binding and accepted ALPN.
 * @param delay Delay used to distribute cancellation across a polling interval.
 * @return Time from the stop request to the blocked thread reporting cancellation.
 * @throws std::runtime_error If the wait does not finish through cancellation.
 */
microseconds MeasureStop(const EndpointOptions& options, milliseconds delay) {
    Endpoint                endpoint(options);
    std::atomic_bool        starting = false;
    XOS::NetP2p::StopSource stop;
    auto                    completed = std::async(std::launch::async, [&] {
        starting.store(true, std::memory_order_release);
        try {
            static_cast<void>(endpoint.AcceptFor(2s, stop.get_token()));
        } catch (const std::system_error& error) {
            if (error.code() == std::errc::operation_canceled) {
                return steady_clock::now();
            }
            throw;
        }
        throw std::runtime_error("Wait did not report cancellation");
    });
    while (!starting.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
    std::this_thread::sleep_for(delay);
    const auto signaled = steady_clock::now();
    stop.request_stop();
    return duration_cast<microseconds>(completed.get() - signaled);
}

}  // namespace

/**
 * @brief Prints fixed-workload idle wakeup and cancellation results.
 * @return Zero on success or 77 when native QUIC is unavailable.
 */
int main() {
    if (!Endpoint::IsSupported()) {
        return 77;
    }
    const EndpointOptions options{"127.0.0.1", 0, {"xos/perf/1"}};
    const auto            wakeups = CountWakeups(options);

    std::vector<microseconds> samples;
    samples.reserve(kSamples);
    for (int i = 0; i < kSamples; ++i) {
        samples.push_back(MeasureStop(options, milliseconds(21 + i % 8)));
    }
    std::sort(samples.begin(), samples.end());
    std::cout << "Idle wakeups in " << kIdleTime.count() << " ms: " << wakeups << '\n'
              << "Cancellation p50 (us): " << samples[kSamples / 2].count() << '\n'
              << "Cancellation p95 (us): " << samples[(95 * kSamples + 99) / 100 - 1].count()
              << '\n';
}
