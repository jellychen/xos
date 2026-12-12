/**
 * @file allocation-bench.cc
 * @brief Runs the same C allocation and STL workloads with either linked allocator.
 */

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <list>
#include <map>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

/**
 * @brief Retains a window of variable-size allocations while replacing blocks in FIFO order.
 * @param iterations Number of allocation and release operations to perform.
 * @param seed Initial state of the size generator.
 * @return Checksum based on the data in the retired allocations.
 */
std::uint64_t RunCAllocations(std::size_t iterations, std::uint32_t seed) {
    // Keep blocks live across iterations so calls cannot collapse into unused malloc/free pairs.
    std::array<unsigned char*, 512> blocks{};
    std::uint64_t                   checksum = 0;
    for (std::size_t index = 0; index < iterations; ++index) {
        // Reuse the oldest slot and vary the new allocation across small size classes.
        auto& slot = blocks[index % blocks.size()];
        if (slot != nullptr) {
            checksum += slot[0];
            std::free(slot);
        }
        seed            = seed * 1664525u + 1013904223u;
        const auto size = std::size_t{16} + ((seed >> 16u) & 2047u);
        slot            = static_cast<unsigned char*>(std::malloc(size));
        if (slot == nullptr) {
            std::abort();
        }
        slot[0]        = static_cast<unsigned char>(seed);
        slot[size - 1] = static_cast<unsigned char>(seed >> 8u);
    }

    // Drain the remaining live blocks before stopping the timer.
    for (auto* block : blocks) {
        std::free(block);
    }
    return checksum;
}

/**
 * @brief Runs independent allocation streams with four concurrent threads.
 * @return Sum of the worker checksums.
 */
std::uint64_t RunConcurrentAllocations() {
    // Workers own separate result slots and are joined before reading them.
    std::array<std::uint64_t, 4> checksums{};
    {
        std::array<std::jthread, checksums.size()> workers;
        for (std::size_t index = 0; index < workers.size(); ++index) {
            workers[index] = std::jthread([&, index] {
                checksums[index] = RunCAllocations(2'000'000, static_cast<std::uint32_t>(index));
            });
        }
    }

    // Reduce after all worker destructors have joined.
    return checksums[0] + checksums[1] + checksums[2] + checksums[3];
}

/**
 * @brief Measures growth and destruction with ordinary push_back calls.
 * @tparam Sequence Standard container using its default allocator.
 * @return Checksum of stored values after each growth cycle.
 */
template <class Sequence>
std::uint64_t RunSequenceGrowth() {
    std::uint64_t checksum = 0;
    for (std::size_t iteration = 0; iteration < 60'000; ++iteration) {
        Sequence values;
        // Vary the final size across growth boundaries and exceed short string storage.
        const auto count = 96 + iteration % 64;
        for (std::size_t index = 0; index < count; ++index) {
            values.push_back(static_cast<typename Sequence::value_type>('a' + index % 26));
        }
        for (const auto value : values) {
            checksum += value;
        }
    }
    return checksum;
}

/**
 * @brief Measures node allocation, lookup and destruction with distinct keys.
 * @tparam Map Standard ordered or unordered map using its default allocator.
 * @return Checksum of successful lookups.
 */
template <class Map>
std::uint64_t RunMapGrowth() {
    std::uint64_t checksum = 0;
    for (std::size_t iteration = 0; iteration < 55'000; ++iteration) {
        Map values;
        // The stride is coprime to 128 so every insertion creates a node.
        for (std::size_t index = 0; index < 64; ++index) {
            values.emplace((index * 73 + iteration) % 128, index);
        }
        checksum += values.at(((iteration % 64) * 73 + iteration) % 128);
    }
    return checksum;
}

/**
 * @brief Builds and destroys containers using their ordinary default allocators.
 * @return Checksum based on vector capacity usage, map lookups and string contents.
 */
std::uint64_t RunStlContainers() {
    // Each iteration allocates vector buffers, string storage beyond SSO, and map nodes.
    std::uint64_t checksum = 0;
    for (std::size_t iteration = 0; iteration < 55'000; ++iteration) {
        std::vector<std::string>           labels;
        std::map<std::size_t, std::size_t> lookup;
        for (std::size_t index = 0; index < 64; ++index) {
            labels.emplace_back(40 + ((iteration + index) % 48), 'a' + index % 26);
            lookup.emplace((index * 73 + iteration) % 128, index);
        }
        checksum += labels[iteration % labels.size()].size();
        checksum += labels[lookup.at(iteration % 128)].back();
        checksum += lookup.size();
    }
    return checksum;
}

/**
 * @brief Measures one workload and emits its runtime and checksum.
 * @param name Stable label used to pair the two benchmark binaries' measurements.
 * @param workload Function that performs allocation work and returns a checksum.
 */
void Measure(const char* name, std::uint64_t (*workload)()) {
    // Time the workload only, excluding output and process startup.
    const auto start    = std::chrono::steady_clock::now();
    const auto checksum = workload();
    const auto elapsed  = std::chrono::steady_clock::now() - start;
    std::printf(
        "%s %.3f %llu\n",
        name,
        std::chrono::duration<double, std::milli>(elapsed).count(),
        static_cast<unsigned long long>(checksum));
}

}  // namespace

/**
 * @brief Measures C allocation in one and four threads, followed by ordinary STL containers.
 * @return Zero once all measurements complete.
 */
int main() {
    Measure("malloc_1_thread", [] { return RunCAllocations(8'000'000, 1); });
    Measure("malloc_4_threads", RunConcurrentAllocations);
    Measure("stl_containers", RunStlContainers);
    Measure("vector", RunSequenceGrowth<std::vector<int>>);
    Measure("string", RunSequenceGrowth<std::string>);
    Measure("deque", RunSequenceGrowth<std::deque<int>>);
    Measure("list", RunSequenceGrowth<std::list<int>>);
    Measure("map", RunMapGrowth<std::map<std::size_t, std::size_t>>);
    Measure("unordered_map", RunMapGrowth<std::unordered_map<std::size_t, std::size_t>>);
    return 0;
}
