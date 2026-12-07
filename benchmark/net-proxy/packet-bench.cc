/**
 * @file packet-bench.cc
 * @brief Measures packet validation and accounting without native I/O or clock calls per packet.
 */

#include <net-proxy/net-proxy.h>

#include <algorithm>
#include <array>
#include <barrier>
#include <chrono>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <memory>
#include <thread>

namespace {

using namespace XOS::NetProxy;
using XOS::Common::Deadline;

/**
 * @brief Fixed 64-byte IPv4 packet with its total length in network order.
 */
constexpr std::array<std::byte, 64> kPacket{
    std::byte{0x45},
    std::byte{0},
    std::byte{0},
    std::byte{64}};

/**
 * @brief Number of packets processed by each active worker per measurement.
 */
constexpr std::size_t kIterations = 2'000'000;

/**
 * @brief Supplies packets from memory to isolate the common wrapper's overhead.
 */
class BenchmarkDevice final : public PacketDevice {
public:

    /**
     * @brief Expose the fixed device label.
     * @return Static label.
     */
    std::string_view GetName() const noexcept override {
        return "benchmark";
    }

    /**
     * @brief Supply a fixed packet without waiting.
     * @param buffer Writable storage for the packet.
     * @param deadline Unused monotonic deadline.
     * @return Number of packet bytes or message_size when the buffer is too small.
     */
    Result<std::size_t> ReadPacket(std::span<std::byte> buffer, Deadline deadline) noexcept
        override {
        static_cast<void>(deadline);
        if (buffer.size() < kPacket.size()) {
            return Result<std::size_t>::Failure(std::make_error_code(std::errc::message_size));
        }
        std::ranges::copy(kPacket, buffer.begin());
        return Result<std::size_t>::Success(kPacket.size());
    }

    /**
     * @brief Accept a packet without waiting.
     * @param packet Packet validated by the wrapper.
     * @param deadline Unused monotonic deadline.
     * @return Success.
     */
    Result<void> WritePacket(std::span<const std::byte> packet, Deadline deadline) noexcept
        override {
        static_cast<void>(packet);
        static_cast<void>(deadline);
        return Result<void>::Success();
    }
};

/**
 * @brief Exit with a diagnostic if packet I/O or accounting is incorrect.
 * @param success True when the measurement can continue.
 */
void Verify(bool success) {
    if (!success) {
        std::cerr << "packet I/O or accounting failed\n";
        std::exit(1);
    }
}

/**
 * @brief Time the requested directions after the workers have reached the starting barrier.
 * @param read Run a receive worker.
 * @param write Run a send worker.
 * @return Aggregate million packets per second for the active workers.
 */
double Measure(bool read, bool write) {
    auto opened = VirtualNetwork::Adopt(std::make_unique<BenchmarkDevice>());
    Verify(static_cast<bool>(opened));
    auto& network = opened.GetValue();

    // Use the same clock-free deadline for each packet. Sample time when each barrier completes.
    const auto deadline = Deadline(Deadline::TimePoint::max());
    const auto workers  = static_cast<std::ptrdiff_t>(read) + static_cast<std::ptrdiff_t>(write);
    Deadline::TimePoint before;
    Deadline::TimePoint after;
    std::barrier start(workers + 1, [&before]() noexcept { before = Deadline::Clock::now(); });
    std::barrier finish(workers + 1, [&after]() noexcept { after = Deadline::Clock::now(); });
    std::jthread reader;
    std::jthread writer;
    if (read) {
        reader = std::jthread([&]() {
            std::array<std::byte, kPacket.size()> buffer;
            start.arrive_and_wait();
            for (std::size_t index = 0; index < kIterations; ++index) {
                const auto result = network.ReadPacket(buffer, deadline);
                Verify(result && result.GetValue() == kPacket.size());
            }
            finish.arrive_and_wait();
        });
    }
    if (write) {
        writer = std::jthread([&]() {
            start.arrive_and_wait();
            for (std::size_t index = 0; index < kIterations; ++index) {
                Verify(static_cast<bool>(network.WritePacket(kPacket, deadline)));
            }
            finish.arrive_and_wait();
        });
    }

    start.arrive_and_wait();
    finish.arrive_and_wait();
    const auto elapsed = std::chrono::duration<double>(after - before);

    // Each barrier arrival happens after that worker's final counter update.
    const auto stats = network.GetTrafficStats();
    Verify(
        stats.packets_from_system_ == (read ? kIterations : 0) &&
        stats.packets_to_system_ == (write ? kIterations : 0) &&
        stats.bytes_from_system_ == stats.packets_from_system_ * kPacket.size() &&
        stats.bytes_to_system_ == stats.packets_to_system_ * kPacket.size());
    return static_cast<double>(workers) * kIterations / elapsed.count() / 1'000'000;
}

/**
 * @brief Take a median of measurements after an untimed warm-up.
 * @param read Include reads.
 * @param write Include writes.
 * @return Median aggregate rate in million packets per second.
 */
double MedianRate(bool read, bool write) {
    static_cast<void>(Measure(read, write));
    std::array<double, 7> samples;
    for (auto& sample : samples) {
        sample = Measure(read, write);
    }
    std::ranges::sort(samples);
    return samples[samples.size() / 2];
}

}  // namespace

/**
 * @brief Report median receive, send and full-duplex packet rates.
 * @return Zero if I/O and counters were correct on every run.
 */
int main() {
    std::cout << std::fixed << std::setprecision(2);
    std::cout << "receive " << MedianRate(true, false) << " Mpps\n";
    std::cout << "send    " << MedianRate(false, true) << " Mpps\n";
    std::cout << "duplex  " << MedianRate(true, true) << " Mpps\n";
}
