/**
 * @file test-parallel.cc
 * @brief Exercises the synchronous parallel algorithms with both backends.
 */

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/threading/parallel.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <thread>
#include <vector>

namespace XOS::Common::Tests {

/**
 * @brief Verifies borrowed callbacks, disjoint ranges, serial limits, and exception propagation.
 */
void TestParallel() {
    using namespace Threading;

    // Check coverage across zero and across the overflow boundary of an eight-bit signed width.
    constexpr auto                               kFirst = std::numeric_limits<std::int8_t>::min();
    constexpr auto                               kLast  = std::numeric_limits<std::int8_t>::max();
    std::array<std::atomic<int>, kLast - kFirst> visits{};
    const auto record = [&visits](std::int8_t begin, std::int8_t end) {
        CHECK(begin < end);
        for (auto index = begin; index < end; ++index) {
            ++visits[static_cast<std::size_t>(index - kFirst)];
        }
    };
    ParallelForRanges(kFirst, kLast, record, {.grain_size_ = 7, .max_concurrency_ = 2});
    for (const auto& count : visits) {
        CHECK(count.load() == 1);
    }

    // Check the other end of the largest standard unsigned index type.
    constexpr auto                  kTop = std::numeric_limits<std::uint64_t>::max();
    std::array<std::atomic<int>, 4> topVisits{};
    ParallelFor(kTop - topVisits.size(), kTop, [&topVisits](std::uint64_t index) {
        ++topVisits[static_cast<std::size_t>(index - (kTop - topVisits.size()))];
    });
    for (const auto& count : topVisits) {
        CHECK(count.load() == 1);
    }

    // Verify the callback and storage need only be borrowed, even for move-only elements.
    std::vector<std::unique_ptr<int>> values(32);
    std::atomic<int>                  total{0};
    auto allocate = [value = std::make_unique<int>(7)](std::unique_ptr<int>& element) mutable {
        element = std::make_unique<int>(*value);
    };
    ParallelForEach(values, allocate);
    ParallelForEach(std::span<const std::unique_ptr<int>>{values}, [&total](const auto& value) {
        CHECK(value);
        total.fetch_add(*value, std::memory_order_relaxed);
    });
    CHECK(total.load() == 32 * 7);

    // A serial limit uses the calling thread even when the linked backend offers parallelism.
    const auto caller = std::this_thread::get_id();
    ParallelFor(
        0,
        16,
        [&caller](int) { CHECK(std::this_thread::get_id() == caller); },
        {.max_concurrency_ = 1});
    ParallelFor(2, 1, [](int) { CHECK(false); });
    ParallelForEach(std::span<int>{}, [](int&) { CHECK(false); });
    ParallelInvoke();

    // Independent move-only and mutable tasks execute without copying their captures.
    int  firstResult  = 0;
    int  secondResult = 0;
    auto firstTask    = [value = std::make_unique<int>(5), &firstResult]() mutable {
        firstResult = *value;
        value.reset();
    };
    ParallelInvoke(firstTask, [&secondResult] { secondResult = 9; });
    CHECK(firstResult == 5 && secondResult == 9);

    // Callers can reuse the scheduler after an exception has propagated.
    bool threw = false;
    try {
        ParallelFor(0, 64, [](int index) {
            if (index == 3) {
                throw std::runtime_error("parallel callback");
            }
        });
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);
    ParallelInvoke(
        {.max_concurrency_ = 1}, [&caller] { CHECK(std::this_thread::get_id() == caller); });

    // The serial backend reports itself and delivers a single range regardless of grain size.
    std::atomic<int> visited{0};
    std::atomic<int> ranges{0};
    ParallelForRanges(
        0,
        63,
        [&](int begin, int end) {
            visited.fetch_add(end - begin, std::memory_order_relaxed);
            ranges.fetch_add(1, std::memory_order_relaxed);
        },
        {.grain_size_ = 3});
    CHECK(visited.load() == 63);
    if (!HasOneTbb()) {
        CHECK(ranges.load() == 1);
    }

    // Reject invalid scheduling options consistently on both backends.
    threw = false;
    try {
        ParallelFor(0, 2, [](int) { CHECK(false); }, {.grain_size_ = 0});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    CHECK(threw);

    threw = false;
    try {
        ParallelFor(
            0,
            2,
            [](int) { CHECK(false); },
            {
                .max_concurrency_ = static_cast<std::size_t>(std::numeric_limits<int>::max()) + 1,
            });
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    CHECK(threw);
}

}  // namespace XOS::Common::Tests
