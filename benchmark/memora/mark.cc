/**
 * @file mark.cc
 * @brief Times full collections of a fixed live cyclic graph with independent roots.
 */

#include "graph.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>

/**
 * @brief Measures synchronous cycles after warming the permanent worker pool.
 * @param argc Argument count including program name.
 * @param argv Marker count, root count, depth and repetitions.
 * @return Zero on successful validation.
 */
int main(int argc, char** argv) {
    if (argc != 5) {
        return 2;
    }

    /*
     * Keep the graph fixed across all implementations and exclude setup from timing.
     */
    const auto markers = std::strtoull(argv[1], nullptr, 10);
    const auto count   = std::strtoull(argv[2], nullptr, 10);
    const auto depth   = std::strtoull(argv[3], nullptr, 10);
    const auto rounds  = std::strtoull(argv[4], nullptr, 10);
    if (!count || !depth || !rounds || depth > 1024 || count > 16777216 / depth || rounds > 65536) {
        return 2;
    }
    XOS::Memora::Heap   heap(128 * 1024 * 1024, 0, markers);
    XOS::Memora::Thread gc(heap);
    auto                roots = gc.MakeBatch<Fixture::Node>(count);
    if (roots.Capacity() != count) {
        return 1;
    }
    Fixture::BuildGraph(gc, roots, depth);
    gc.Collect();
    gc.Collect();

    /*
     * Exclude both warmup collections and verification from the measured region.
     */
    const auto initial = heap.Stats();
    const auto start   = std::chrono::steady_clock::now();
    for (std::size_t i = 0; i < rounds; ++i) {
        gc.Collect();
    }
    const auto elapsed = std::chrono::steady_clock::now() - start;
    const auto stats   = heap.Stats();
    Fixture::VerifyGraph(roots, depth);
    if (stats.live_ != count * depth || stats.cycles_ - initial.cycles_ != rounds) {
        return 1;
    }
    roots.Clear();
    gc.Collect();
    if (heap.Stats().reserved_bytes_) {
        return 1;
    }
    std::printf(
        "%.9f %llu %llu %llu\n",
        std::chrono::duration<double>(elapsed).count(),
        static_cast<unsigned long long>(stats.cycles_ - initial.cycles_),
        static_cast<unsigned long long>(stats.parallel_cycles_ - initial.parallel_cycles_),
        static_cast<unsigned long long>(stats.helper_blocks_ - initial.helper_blocks_));
}
