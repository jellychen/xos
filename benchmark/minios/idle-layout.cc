/**
 * @file idle-layout.cc
 * @brief Measures the actual idle FIFO with two slot strides and identical handoffs.
 */

#include "process/idle-queue.h"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <vector>

namespace {

using XOS::MiniOS::Detail::IdleQueue;
using XOS::MiniOS::Detail::IdleSlot;

/**
 * @brief Reproduces the previous AArch64 slot stride without exercising unrelated kernel code.
 */
struct alignas(64) StridedSlot {
    /**
     * @brief Bytes occupied by other mailbox fields before the former FIFO position.
     */
    unsigned char prefix_[128];

    /**
     * @brief Destination accessed by the same IdleQueue implementation.
     */
    unsigned idle_cpu_;

    /**
     * @brief Remaining metadata, stack and tail alignment in the old record.
     */
    unsigned char suffix_[4288 - 128 - sizeof(unsigned)];
};

static_assert(sizeof(StridedSlot) == 4288 && offsetof(StridedSlot, idle_cpu_) == 128);
static_assert(sizeof(IdleSlot) == sizeof(unsigned));

/**
 * @brief Offers a full queue, checks each grant and refills it across the wrap boundary.
 * @tparam Slot Storage layout under test.
 * @param slots Preallocated ring with one spare position.
 * @return Nanoseconds per transferred and requeued CPU, excluding allocation and setup.
 */
template <typename Slot>
double Measure(std::vector<Slot>& slots) {
    const unsigned     workers    = static_cast<unsigned>(slots.size()) - 1;
    constexpr unsigned kTransfers = 1u << 20;
    const unsigned     rounds     = kTransfers / workers;
    IdleQueue<Slot>    queue;
    queue.Initialize(slots.data(), workers + 1);
    for (unsigned cpu = 1; cpu <= workers; ++cpu) {
        queue.Push(cpu);
    }

    const auto start = std::chrono::steady_clock::now();
    for (unsigned round = 0; round < rounds; ++round) {
        queue.Offer(workers);
        const auto range = queue.Claim(workers);
        assert(range.first_ == 0 && range.count_ == workers);
        for (unsigned i = 0; i < range.count_; ++i) {
            assert(queue.At(range.first_ + i) == i + 1);
        }
        /*
         * Keep the receiver's reads separate from the donor's verification.
         * Contended transfers are exercised by the concurrent queue test.
         */
        std::atomic_signal_fence(std::memory_order_seq_cst);
        unsigned   expected = 1;
        const auto count    = queue.Close([&](unsigned cpu) { assert(cpu == expected++); });
        assert(count == workers && !queue.Front() && expected == workers + 1);
        for (unsigned cpu = 1; cpu <= workers; ++cpu) {
            queue.Push(cpu);
        }
    }
    const auto elapsed = std::chrono::steady_clock::now() - start;
    return std::chrono::duration<double, std::nano>(elapsed).count() / (rounds * workers);
}

}  // namespace

/**
 * @brief Alternates measurement order, using equal CPU counts and verified work.
 * @return Zero after all three topologies complete.
 */
int main() {
    for (unsigned workers : {8u, 256u, 4096u}) {
        std::vector<StridedSlot> strided(workers + 1);
        std::vector<IdleSlot>    compact(workers + 1);
        for (unsigned i = 0; i < 6; ++i) {
            double before;
            double after;
            if (i % 2) {
                after  = Measure(compact);
                before = Measure(strided);
            } else {
                before = Measure(strided);
                after  = Measure(compact);
            }
            std::printf(
                "Idle layout: %u workers trial %u stride=%.3f compact=%.3f ns/CPU PASS\n",
                workers,
                i + 1,
                before,
                after);
        }
    }
}
