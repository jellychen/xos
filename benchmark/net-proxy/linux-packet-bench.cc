/**
 * @file linux-packet-bench.cc
 * @brief Compares single and batch transfers over real Linux datagram sockets.
 */

#include <net-proxy/net-proxy.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <string_view>

#include <sys/socket.h>

namespace {

using namespace XOS::NetProxy;
using XOS::Common::Deadline;

/**
 * @brief Number of packets staged in the socket for each measured transfer.
 */
constexpr std::size_t kBatchSize = 32;

/**
 * @brief Number of batches sent and received in each measurement.
 */
constexpr std::size_t kIterations = 4'000;

/**
 * @brief Test storage for the largest packet used by this benchmark.
 */
using Buffer = std::array<std::byte, 1400>;

/**
 * @brief Abort when traffic or its accounting differs from the expected result.
 * @param success True on success.
 * @param description Reason to print if the assertion fails.
 */
void Verify(bool success, std::string_view description) {
    if (!success) {
        std::cerr << description << '\n';
        std::exit(1);
    }
}

/**
 * @brief Measure packets delivered through a real AF_UNIX datagram socket pair.
 * @param length Size of each test IP packet in bytes.
 * @param batch Use the batched API when true and single-packet I/O when false.
 * @return Million delivered packets per second, counting each delivery once.
 */
double Measure(std::size_t length, bool batch) {
    std::array<int, 2> sockets{};
    Verify(socketpair(AF_UNIX, SOCK_DGRAM, 0, sockets.data()) == 0, "socketpair failed");
    auto sender = VirtualNetwork::AdoptDescriptor(sockets[0], "sender");
    auto reader = VirtualNetwork::AdoptDescriptor(sockets[1], "reader");
    Verify(sender && reader, "unable to adopt datagram endpoints");

    // A marker in each IP header makes out-of-order or misdirected packets visible.
    std::array<Buffer, kBatchSize>         inputs{};
    std::array<Buffer, kBatchSize>         outputs;
    std::array<PacketView, kBatchSize>     packets;
    std::array<PacketReadSlot, kBatchSize> slots;
    for (std::size_t index = 0; index < kBatchSize; ++index) {
        auto& input          = inputs[index];
        input[0]             = std::byte{0x45};
        input[2]             = static_cast<std::byte>(length >> 8);
        input[3]             = static_cast<std::byte>(length & 0xff);
        input[4]             = static_cast<std::byte>(index);
        packets[index]       = PacketView(input).first(length);
        slots[index].buffer_ = std::span(outputs[index]).first(length);
    }

    // Endpoints are exercised in order, so a readiness wait would indicate a broken fixture.
    constexpr Deadline noWait(Deadline::TimePoint::min());
    const auto         before = Deadline::Clock::now();
    for (std::size_t iteration = 0; iteration < kIterations; ++iteration) {
        if (batch) {
            const auto written = sender.GetValue().WritePackets(packets, noWait);
            Verify(written.packets_written_ == kBatchSize && !written.error_, "short batch write");
            const auto received = reader.GetValue().ReadPackets(slots, noWait);
            Verify(received && received.GetValue() == kBatchSize, "short batch read");
        } else {
            for (const auto packet : packets) {
                Verify(
                    static_cast<bool>(sender.GetValue().WritePacket(packet, noWait)),
                    "single write failed");
            }
            for (auto& slot : slots) {
                const auto received = reader.GetValue().ReadPacket(slot.buffer_, noWait);
                Verify(received && received.GetValue() == length, "single read failed");
                slot.size_ = received.GetValue();
            }
        }
        for (std::size_t index = 0; index < kBatchSize; ++index) {
            const auto packet = slots[index].GetPacket();
            Verify(packet.size() == length && packet[4] == packets[index][4], "wrong packet");
        }
    }
    const auto elapsed = std::chrono::duration<double>(Deadline::Clock::now() - before);

    constexpr auto delivered = kBatchSize * kIterations;
    const auto     sent      = sender.GetValue().GetTrafficStats();
    const auto     received  = reader.GetValue().GetTrafficStats();
    Verify(
        sent.packets_to_system_ == delivered && sent.bytes_to_system_ == delivered * length &&
            received.packets_from_system_ == delivered &&
            received.bytes_from_system_ == delivered * length,
        "incorrect traffic counters");
    return delivered / elapsed.count() / 1'000'000;
}

/**
 * @brief Print warmed-up median throughput for alternating single and batch runs.
 * @param length Packet size in bytes.
 */
void Compare(std::size_t length) {
    static_cast<void>(Measure(length, false));
    static_cast<void>(Measure(length, true));
    std::array<double, 7> single;
    std::array<double, 7> batch;
    for (std::size_t index = 0; index < single.size(); ++index) {
        if (index % 2 == 0) {
            single[index] = Measure(length, false);
            batch[index]  = Measure(length, true);
        } else {
            batch[index]  = Measure(length, true);
            single[index] = Measure(length, false);
        }
    }
    std::ranges::sort(single);
    std::ranges::sort(batch);
    const auto baseline = single[single.size() / 2];
    const auto improved = batch[batch.size() / 2];
    std::cout << length << " bytes, single " << baseline << " Mpps, batch " << improved << " Mpps, "
              << improved / baseline << "x\n";
}

}  // namespace

/**
 * @brief Report real datagram throughput for small and near-MTU IP packets.
 * @return Zero when every measured delivery and the statistics are correct.
 */
int main() {
    std::cout << std::fixed << std::setprecision(3);
    Compare(64);
    Compare(1400);
}
