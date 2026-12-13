/**
 * @file idle-queue.cc
 * @brief Stress the same concurrent reservation protocol used by the boot scheduler.
 */

#include "process/idle-queue.h"

#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <thread>

namespace {

struct Slot {
    /**
     * @brief CPU identifier stored in the idle FIFO.
     */
    unsigned idle_cpu_;

    /**
     * @brief Release flag observed by workers claiming this entry.
     */
    std::atomic<bool> published_;
};

constexpr unsigned kWorkers = 256;
constexpr unsigned kRounds  = 10000;

}  // namespace

int main() {
    std::array<Slot, kWorkers + 1>       slots{};
    XOS::MiniOS::Detail::IdleQueue<Slot> queue;
    queue.Initialize(slots.data(), slots.size());
    assert(!queue.Front());
    for (unsigned cpu = 1; cpu <= kWorkers; ++cpu) {
        queue.Push(cpu);
    }

    /*
     * Close without a donor, then leave part of an offer unused.
     */
    queue.Offer(kWorkers);
    assert(!queue.Close([](unsigned) { assert(false); }));
    queue.Offer(7);
    const auto part = queue.Claim(3);
    assert(part.first_ == 0 && part.count_ == 3);
    unsigned expected = 1;
    assert(queue.Close([&](unsigned cpu) { assert(cpu == expected++); }) == 3);
    assert(!queue.Claim(1).count_ && queue.Front() == 4);
    for (unsigned cpu = 1; cpu <= 3; ++cpu) {
        queue.Push(cpu);
    }

    std::atomic<bool>          stop{};
    std::array<std::thread, 8> donors;
    for (unsigned i = 0; i < donors.size(); ++i) {
        donors[i] = std::thread([&, i] {
            while (!stop.load(std::memory_order_relaxed)) {
                const auto range = queue.Claim(i + 1);
                if (!range.count_) {
                    std::this_thread::yield();
                }
                for (unsigned j = 0; j < range.count_; ++j) {
                    const unsigned cpu = queue.At(range.first_ + j);
                    assert(cpu && cpu <= kWorkers);
                    const bool duplicate =
                        slots[cpu].published_.exchange(true, std::memory_order_release);
                    assert(!duplicate);
                }
            }
        });
    }

    const auto begin = std::chrono::steady_clock::now();
    unsigned   total = 0;
    for (unsigned i = 0; i < kRounds; ++i) {
        const unsigned limit = i % 2 ? 1 : kWorkers + 1;
        queue.Offer(limit);

        /*
         * Alternate a contested final slot with early closure of a full offer.
         */
        while (!slots[expected].published_.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        const unsigned first   = expected;
        const unsigned claimed = queue.Close([&](unsigned cpu) {
            assert(cpu == expected);
            while (!slots[cpu].published_.exchange(false, std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            expected = expected % kWorkers + 1;
        });
        assert(claimed && claimed <= limit && claimed <= kWorkers);
        for (unsigned j = 0; j < claimed; ++j) {
            queue.Push((first - 1 + j) % kWorkers + 1);
        }
        total += claimed;
    }
    const auto elapsed = std::chrono::steady_clock::now() - begin;
    stop.store(true);
    for (auto& donor : donors) {
        donor.join();
    }
    for (unsigned i = 0; i < kWorkers; ++i) {
        assert(queue.Front() == expected && !slots[expected].published_.load());
        expected = expected % kWorkers + 1;
        queue.Pop();
    }
    assert(!queue.Front());
    std::printf(
        "Idle queue: %u rounds, %u claims, %.1f ns/round: PASS\n",
        kRounds,
        total,
        std::chrono::duration<double, std::nano>(elapsed).count() / kRounds);
}
