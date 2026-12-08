/**
 * @file test-adapters.cc
 * @brief Exercises the Common aliases for Abseil containers, CRC, and synchronization.
 */

#include "../../../../common/container/btree.h"
#include "../../../../common/container/sequence.h"
#include "../../../../common/container/swiss-table.h"
#include "../../../../common/crc/crc32c.h"
#include "../../../../common/diagnostics/check.h"
#include "../../../../common/synchronization/barrier.h"
#include "../../../../common/synchronization/mutex.h"
#include "../../../../common/synchronization/notification.h"

#include <string_view>
#include <thread>

namespace XOS::Common::Tests {

/**
 * @brief Verify small-storage growth, ordered traversal, and stable node addresses.
 */
void TestContainers() {
    InlinedVector<int, 2> small{1, 2};
    small.push_back(3);
    CHECK(small.size() == 3 && small.front() == 1 && small.back() == 3);

    FixedArray<int, 2> fixed(3, 7);
    CHECK(fixed.size() == 3 && fixed.back() == 7);

    FlatHashMap<int, int> flat{{{1, 2}}};
    flat.insert_or_assign(1, 4);
    CHECK(flat.at(1) == 4);
    NodeHashMap<int, int> nodes{{{1, 2}}};
    const int*            stable = &nodes.at(1);
    nodes.reserve(256);
    CHECK(&nodes.at(1) == stable && *stable == 2);

    BTreeMultiSet<int> ordered{4, 5, 1, 4};
    CHECK(*ordered.begin() == 1 && ordered.count(4) == 2);
    ChunkedQueue<int, 2> queue;
    for (int value = 0; value < 16; ++value) {
        queue.push_back(value);
    }
    for (int expected = 0; expected < 16; ++expected) {
        CHECK(queue.front() == expected);
        queue.pop_front();
    }
    CHECK(queue.empty());
}

/**
 * @brief Verify a known CRC32C and recombination of separate byte ranges.
 */
void TestCrc() {
    constexpr std::string_view kText  = "123456789";
    const auto                 prefix = ComputeCrc32c(kText.substr(0, 4));
    const auto                 suffix = ComputeCrc32c(kText.substr(4));
    const auto                 all    = ComputeCrc32c(kText);
    CHECK(all == Crc32c{0xe3069283U});
    CHECK(ExtendCrc32c(prefix, kText.substr(4)) == all);
    CHECK(ConcatCrc32c(prefix, suffix, 5) == all);
    CHECK(RemoveCrc32cPrefix(prefix, all, 5) == suffix);
}

/**
 * @brief Publish a mutex-protected result and rendezvous between two native threads.
 */
void TestSynchronization() {
    Mutex        mutex;
    Notification ready;
    Barrier      barrier(2);
    int          value      = 0;
    bool         workerLast = false;
    std::thread  worker([&] {
        {
            MutexLock hold(mutex);
            value = 42;
        }
        ready.Notify();
        workerLast = barrier.Block();
    });
    CHECK(ready.WaitForNotificationWithTimeout(absl::Seconds(5)));
    {
        MutexLock hold(mutex);
        CHECK(value == 42);
    }
    const bool callerLast = barrier.Block();
    worker.join();
    CHECK(workerLast != callerLast);
}

}  // namespace XOS::Common::Tests
