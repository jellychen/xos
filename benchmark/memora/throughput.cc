/**
 * @file throughput.cc
 * @brief Timed shared-heap graph publication with a final synchronous collection.
 */

#include "node.h"

#include <memory>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#if !MEMORA_SINGLE_THREAD
#include <thread>
#endif
#include <vector>

namespace {

using namespace XOS::Memora;
using Fixture::Node;

/**
 * @brief Publishes successive nodes into a bounded set of escaped roots.
 * @param heap Shared allocation domain.
 * @param count Number of replacements.
 * @param retained Power-of-two number of anchors or zero for a shared slot.
 * @param shared Shared owner for hot-slot contention or null for private anchors.
 * @return Checksum of values read back from atomic edges.
 */
std::uint64_t
Publish(Heap& heap, std::size_t count, std::size_t retained, const Persistent<Node>* shared) {
    /*
     * Each thread owns its anchors. Every node escapes through an atomic slot.
     */
    Thread                   thread(heap);
    std::vector<Local<Node>> anchors;
    if (shared) {
        anchors.push_back(shared->Lock(thread));
        retained = 1;
    }
    anchors.reserve(retained);
    for (std::size_t i = 0; !shared && i < retained; ++i) {
        anchors.push_back(thread.Make<Node>(i));
    }

    /*
     * Read after publication to ensure the initialized payload is visible.
     */
    std::uint64_t sum = 0;
    for (std::size_t i = 1; i <= count; ++i) {
        auto& anchor = anchors[i & (retained - 1)];
        if (!anchor.Emplace(shared ? 1 : i)) {
            std::abort();
        }
        sum += anchor.Read(&Node::value_).value_or(0);
    }
    return sum;
}

}

/**
 * @brief Runs a fixed workload and prints counters for the comparison driver.
 * @param argc Argument count including program name.
 * @param argv Workers, operations per worker and retained anchors.
 * @return Nonzero for invalid input or checksum mismatch.
 */
int main(int argc, char** argv) {
    if (argc != 4) {
        return 2;
    }

    /*
     * The driver uses the same triplet for both implementations.
     */
    const auto workers  = std::strtoull(argv[1], nullptr, 10);
    const auto count    = std::strtoull(argv[2], nullptr, 10);
    const auto retained = std::strtoull(argv[3], nullptr, 10);
    if (!workers || !count || (retained & (retained - 1))) {
        return 2;
    }

    /*
     * Include worker lifetime and heap cleanup, excluding process startup.
     */
    Heap heap;
#if !MEMORA_SINGLE_THREAD
    std::vector<std::thread> jobs;
#else
    if (workers != 1) {
        return 2;
    }
#endif
    std::vector<std::uint64_t> results(workers);

    /*
     * A stationary root keeps a single anchor visible to all competing writers.
     */
    std::unique_ptr<Persistent<Node>> shared;
    if (!retained) {
        Thread setup(heap);
        shared = std::make_unique<Persistent<Node>>(Local<Node>::Make(setup, 0));
    }
    const auto start = std::chrono::steady_clock::now();
#if MEMORA_SINGLE_THREAD
    results[0] = Publish(heap, count, retained, shared.get());
#else
    for (std::size_t i = 0; i < workers; ++i) {
        jobs.emplace_back([&, i] { results[i] = Publish(heap, count, retained, shared.get()); });
    }
    for (auto& job : jobs) {
        job.join();
    }
#endif

    /*
     * Force a fresh snapshot after the workers release every root.
     */
    shared.reset();
    Thread mainThread(heap);
    mainThread.Collect();
    const auto elapsed = std::chrono::steady_clock::now() - start;
    const auto seconds = std::chrono::duration<double>(elapsed).count();
    const auto stats   = heap.Stats();
    for (const auto sum : results) {
        if (sum != (retained ? count * (count + 1) / 2 : count)) {
            return 1;
        }
    }
    std::printf(
        "%.6f %llu %zu %llu %llu %llu\n",
        seconds,
        static_cast<unsigned long long>(stats.cycles_),
        stats.peak_bytes_,
        static_cast<unsigned long long>(stats.max_pause_ns_),
        static_cast<unsigned long long>(stats.pauses_),
        static_cast<unsigned long long>(stats.long_pauses_));
    return stats.live_ ? 1 : 0;
}
