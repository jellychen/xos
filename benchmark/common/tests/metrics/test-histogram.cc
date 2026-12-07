/**
 * @file test-histogram.cc
 * @brief Exercises Common's metrics contracts.
 */

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/metrics/histogram.h"
#include "../../../../common/functional/scope-exit.h"

#include <cstdint>
#include <stdexcept>
#include <thread>
#include <vector>

namespace XOS::Common::Tests {

/**
 * @brief Check concurrent bucket updates and inclusive threshold semantics.
 */
void TestHistogram() {
    XOS::Common::Histogram histogram({0, 10, 20});
    CHECK(histogram.Snapshot().count_ == 0 && !histogram.Snapshot().min_);
    {
        std::thread     first([&] {
            histogram.Record(-1);
            histogram.Record(0);
            histogram.Record(11);
        });
        const ScopeExit joinFirst([&first]() noexcept { first.join(); });
        std::thread     second([&] {
            histogram.Record(10);
            histogram.Record(20);
            histogram.Record(21);
        });
        second.join();
    }
    const auto snapshot = histogram.Snapshot();
    CHECK((snapshot.bucket_counts_ == std::vector<std::uint64_t>{2, 1, 2, 1}));
    CHECK(snapshot.count_ == 6 && snapshot.min_ == -1 && snapshot.max_ == 21);
    try {
        const XOS::Common::Histogram invalid({1, 1});
        CHECK(false);
    } catch (const std::invalid_argument&) {
    }
}

}  // namespace XOS::Common::Tests
