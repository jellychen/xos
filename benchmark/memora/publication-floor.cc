/**
 * @file publication-floor.cc
 * @brief Diagnostic reference for the cost of atomic publication with bounded object reuse.
 */

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <thread>
#include <vector>

namespace {

/**
 * @brief Preallocated records with the same payload and link count as the GC benchmark.
 */
struct Record {
    /**
     * @brief Read-back value and two strong slot equivalents with no collector metadata.
     */
    std::uint64_t        value_ = 1;
    std::atomic<Record*> links_[2]{};
};

/**
 * @brief Times publication into one shared or several private anchors with preallocated targets.
 * @param anchors Preallocated destination records.
 * @param pool Per-worker backing storage valid until join.
 * @param count Replacements per worker.
 * @param retained Private anchor count or zero for shared publication.
 * @return Sum of values observed through the atomic field.
 */
std::uint64_t
Publish(Record* anchors, Record* pool, std::size_t count, std::size_t retained) noexcept {
    /*
     * Alternate two records per anchor. Shared records stay immutable for all readers.
     */
    const auto    width = retained ? retained : 1;
    std::uint64_t sum   = 0;
    for (std::size_t i = 1; i <= count; ++i) {
        /*
         * The previously published record remains readable after replacement.
         */
        auto& slot = anchors[i & (width - 1)].links_[0];
        auto* item = &pool[i & (2 * width - 1)];
        if (retained) {
            item->value_ = i;
        }
        slot.store(item, std::memory_order_release);
        sum += slot.load(std::memory_order_acquire)->value_;
    }
    return sum;
}

}

/**
 * @brief Measures an optimistic reference without allocation, tracing or root handles in the loop.
 * @param argc Number of process arguments.
 * @param argv Worker count, operations and retained anchor count.
 * @return Zero for a valid checksum.
 */
int main(int argc, char** argv) {
    if (argc != 4) {
        return 2;
    }

    /*
     * Use the same bounded workload parameters as the comparison driver.
     */
    const auto workers  = std::strtoull(argv[1], nullptr, 10);
    const auto count    = std::strtoull(argv[2], nullptr, 10);
    const auto retained = std::strtoull(argv[3], nullptr, 10);
    if (!workers || !count || workers > 1024 || retained > 1048576 || (retained & (retained - 1))) {
        return 2;
    }

    /*
     * The hot case shares a single destination and keeps every sender's storage alive.
     */
    const auto                 width   = retained ? retained : 1;
    auto                       anchors = std::make_unique<Record[]>(workers * width);
    auto                       pool    = std::make_unique<Record[]>(2 * workers * width);
    std::vector<std::uint64_t> sums(workers);
    std::vector<std::thread>   jobs;
    const auto                 start = std::chrono::steady_clock::now();
    for (std::size_t i = 0; i < workers; ++i) {
        jobs.emplace_back([&, i] {
            sums[i] =
                Publish(anchors.get() + i * retained, pool.get() + i * width * 2, count, retained);
        });
    }
    for (auto& job : jobs) {
        job.join();
    }

    /*
     * Preserve the validation step while reporting no collector activity.
     */
    const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start);
    for (auto sum : sums) {
        if (sum != (retained ? count * (count + 1) / 2 : count)) {
            return 1;
        }
    }
    std::printf("%.6f 0 0 0\n", seconds.count());
    return 0;
}
