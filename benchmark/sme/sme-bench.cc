/**
 * @file sme-bench.cc
 * @brief Measure two-process round trips separately from full payload traffic.
 */

#include "child.h"

#include <sme/sme.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <numeric>
#include <thread>
#include <vector>

namespace {

using namespace XOS::Sme;
using namespace std::chrono_literals;

/**
 * @brief Use four preallocated frames, then exchange warmed frames before sampling.
 */
constexpr std::size_t kWarmup      = 64;
constexpr std::size_t kSamples     = 10000;
constexpr std::size_t kFullSamples = 128;

/**
 * @brief Configure equal-sized payload slots for each run.
 * @param size Frame size in bytes.
 * @return Matching service policy for both processes.
 */
Options Frames(std::size_t size) {
    Options options;
    options.capacity_ = size;
    options.slots_    = 4;
    return options;
}

/**
 * @brief Read the producer's frame and acknowledge it using the independent event service.
 * @param name Service identity.
 * @param size Frame size in bytes.
 * @param full Read every byte in the bandwidth run.
 */
void Consume(const std::string& name, std::size_t size, bool full) {
    auto reply  = Notifier(name);
    auto frames = Subscribe(name, Frames(size));
    REQUIRE(reply && frames);
    const auto count = kWarmup + (full ? kFullSamples : kSamples);
    for (std::size_t i = 0; i < count; ++i) {
        auto sample = frames->Receive(5s);
        REQUIRE(sample && sample->Info().key_ == i);
        const auto bytes = sample->Bytes();
        REQUIRE(bytes.size() == size && bytes.front() == std::byte(i & 255));
        if (full) {
            const auto sum = std::accumulate(
                bytes.begin(),
                bytes.end(),
                std::uint64_t(0),
                [](std::uint64_t value, std::byte element) {
                    return value + std::to_integer<unsigned>(element);
                });
            REQUIRE(sum == size * (i & 255));
        }
        REQUIRE(reply->Notify(i, 5s));
    }
}

/**
 * @brief Time publish, receive, acknowledgment and event receipt on a monotonic clock.
 * @param executable Current executable path.
 * @param size Logical sample size in bytes.
 * @param full Include complete writes and reads in the measured interval.
 */
void Run(const char* executable, std::size_t size, bool full) {
    using Clock       = std::chrono::steady_clock;
    const auto name   = "sme/bench/" + std::to_string(Clock::now().time_since_epoch().count());
    auto       frames = Publish(name, Frames(size));
    auto       reply  = Listen(name);
    REQUIRE(frames && reply);
    const auto child = Start(executable, (full ? "full" : std::to_string(size)).c_str(), name);
    const auto limit = Clock::now() + 10s;
    while (frames->Peers().size() < 2) {
        REQUIRE(Clock::now() < limit);
        std::this_thread::sleep_for(1ms);
    }
    std::vector<double> times(full ? kFullSamples : kSamples);
    for (std::size_t i = 0; i < times.size() + kWarmup; ++i) {
        const auto start = Clock::now();
        auto       loan  = frames->Borrow(size, 5s);
        REQUIRE(loan);

        /*
         * Warm every mapped page. Only one byte changes in the metadata latency run.
         */
        if (full || i < kWarmup) {
            std::memset(loan->Bytes().data(), static_cast<int>(i & 255), size);
        } else {
            loan->Bytes().front() = std::byte(i & 255);
        }
        REQUIRE(loan->Send(i, 5s));
        auto ack = reply->Receive(5s);
        REQUIRE(ack && ack->Info().key_ == i);
        if (i >= kWarmup) {
            times[i - kWarmup] =
                std::chrono::duration<double, std::micro>(Clock::now() - start).count();
        }
    }
    Join(child);
    std::sort(times.begin(), times.end());
    std::printf(
        "%s %zu B, n=%zu, RTT us p50=%.3f p95=%.3f p99=%.3f",
        full ? "write + checksum" : "one byte touched",
        size,
        times.size(),
        times[times.size() / 2],
        times[times.size() * 95 / 100],
        times[times.size() * 99 / 100]);
    if (full) {
        const auto seconds = std::accumulate(times.begin(), times.end(), 0.0) / 1e6;
        std::printf(", payload %.2f GiB/s", size * times.size() / seconds / (1ull << 30));
    }
    std::puts("");
}

}  // namespace

/**
 * @brief Run the benchmark or its independently launched consumer.
 * @param argc Argument count.
 * @param argv Current program path and optional worker settings.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    constexpr std::size_t kFrame = 4 * 1024 * 1024;
    if (argc == 3) {
        const bool full = std::string_view(argv[1]) == "full";
        Consume(argv[2], full ? kFrame : std::strtoull(argv[1], nullptr, 10), full);
        return 0;
    }
    Run(argv[0], 64, false);
    Run(argv[0], 4096, false);
    Run(argv[0], kFrame, false);
    Run(argv[0], kFrame, true);
    return 0;
}
