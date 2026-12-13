/**
 * @file allocation.cc
 * @brief Times independent 32-byte allocations, verification, and end-to-end reclamation.
 */

#include "components/memora/memora.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string_view>
#include <thread>
#include <vector>

namespace {

using namespace XOS::Memora;

/**
 * @brief Monotonic source for timed allocation loops and whole-job latency.
 */
using Clock = std::chrono::steady_clock;

/**
 * @brief Identical initialized payload in all allocation paths.
 */
struct Value final {
    /**
     * @brief Four words checked after all allocations in the round have completed.
     */
    std::uint64_t words_[4];

    /**
     * @brief Initializes the same four words as the Go implementation.
     * @param seed Nonzero sequence number in the round.
     */
    explicit Value(std::uint64_t seed) noexcept : words_{seed, seed + 1, seed + 2, seed + 3} {
    }
};

static_assert(sizeof(Value) == 32);

/**
 * @brief Verifies that distinct values stayed alive until the end of the batch.
 * @param value Live managed or native instance.
 * @param seed Expected sequence number.
 */
void Verify(const Value& value, std::uint64_t seed) noexcept {
    for (std::size_t index = 0; index < 4; ++index) {
        if (value.words_[index] != seed + index) {
            std::abort();
        }
    }
}

/**
 * @brief Uses ordinary C++ new and delete with a reusable array of unique owners.
 * @param width Values held live simultaneously.
 * @param rounds Number of fill and release cycles.
 * @return Cumulative time spent inside allocation loops.
 */
template <bool Reuse>
Clock::duration System(std::size_t width, std::size_t rounds) {
    /*
     * unique_ptr performs one ordinary delete per reset. No per-round vector allocation.
     */
    std::vector<std::unique_ptr<Value>> values(width);
    Clock::duration                     elapsed{};
    for (std::size_t round = 0; round < rounds; ++round) {
        /*
         * All objects escape into the owner array before validation begins.
         */
        const auto start = Clock::now();
        for (std::size_t i = 0; i < width; ++i) {
            if (Reuse && round) {
                *values[i] = Value(round + i + 1);
            } else {
                values[i] = std::make_unique<Value>(round + i + 1);
            }
        }
        elapsed += Clock::now() - start;
        for (std::size_t i = 0; i < width; ++i) {
            Verify(*values[i], round + i + 1);
        }
        if (!Reuse || round + 1 == rounds) {
            for (auto& value : values) {
                value.reset();
            }
        }
    }
    return elapsed;
}

/**
 * @brief Compares independent Local handles with one contiguous root buffer.
 * @param heap Shared heap owned by the benchmark.
 * @param width Live object count per round.
 * @param rounds Number of fill and release cycles.
 * @return Cumulative time in allocation loops, including any concurrent GC waits.
 */
template <bool Grouped, bool Escape = false>
Clock::duration Managed(Heap& heap, std::size_t width, std::size_t rounds) {
    /*
     * Allocate only the chosen root representation for this worker.
     */
    Thread                    gc(heap);
    auto                      group = gc.MakeBatch<Value>(Grouped ? width : 0);
    std::vector<Local<Value>> locals(Grouped ? 0 : width);
    Clock::duration           elapsed{};
    for (std::size_t round = 0; round < rounds; ++round) {
        /*
         * The hot loop creates one separately traceable object per iteration.
         */
        const auto start = Clock::now();
        if constexpr (Grouped) {
            if (!group.Generate(
                    [round](std::size_t index) noexcept { return Value(round + index + 1); })) {
                std::abort();
            }
        } else {
            for (std::size_t i = 0; i < width; ++i) {
                locals[i] = gc.Make<Value>(round + i + 1);
            }
        }
        elapsed += Clock::now() - start;
        if constexpr (Grouped) {
            group.ForEach([round](std::size_t i, const Value& value) noexcept {
                Verify(value, round + i + 1);
            });
            if constexpr (Escape) {
                /*
                 * Retain one element across Clear to require fresh storage on the next fill.
                 */
                auto keep = group.Get(0);
                group.Clear();
                Verify(*keep, round + 1);
            } else {
                group.Clear();
            }
        } else {
            for (std::size_t i = 0; i < width; ++i) {
                Verify(*locals[i], round + i + 1);
            }
            for (auto& local : locals) {
                local.Reset();
            }
        }
    }
    return elapsed;
}

}

/**
 * @brief Runs the selected allocation mode and includes final reclamation in wall time.
 * @param argc Argument count including the executable name.
 * @param argv Mode, worker count, live width and round count.
 * @return Nonzero on invalid input or incomplete recovery.
 */
int main(int argc, char** argv) {
    if (argc != 5) {
        return 2;
    }

    /*
     * Reject accidental unbounded runs and invalid benchmark modes.
     */
    const std::string_view mode(argv[1]);
    const auto             workers = std::strtoull(argv[2], nullptr, 10);
    const auto             width   = std::strtoull(argv[3], nullptr, 10);
    const auto             rounds  = std::strtoull(argv[4], nullptr, 10);
    if ((mode != "system" && mode != "system-reuse" && mode != "batch-fresh" && mode != "batch" &&
         mode != "local") ||
        !width || !workers || !rounds || workers > 1024 || width > 16777216 || rounds > 16777216) {
        return 2;
    }

    /*
     * The native mode starts no GC worker. Setup and teardown of each job are timed.
     */
    auto heap = (mode == "system" || mode == "system-reuse") ? nullptr : std::make_unique<Heap>();
    std::vector<Clock::duration> samples(workers);
    std::vector<std::thread>     jobs;
    const auto                   start = Clock::now();
    for (std::size_t i = 0; i < workers; ++i) {
        jobs.emplace_back([&, i] {
            if (!heap) {
                samples[i] =
                    mode == "system" ? System<false>(width, rounds) : System<true>(width, rounds);
            } else if (mode == "batch-fresh") {
                samples[i] = Managed<true, true>(*heap, width, rounds);
            } else if (mode == "batch") {
                samples[i] = Managed<true>(*heap, width, rounds);
            } else {
                samples[i] = Managed<false>(*heap, width, rounds);
            }
        });
    }
    for (auto& job : jobs) {
        job.join();
    }
    if (heap) {
        /*
         * Force all old pages and cached spans back to the host.
         */
        Thread gc(*heap);
        gc.Collect();
    }

    /*
     * Loop nanoseconds sum per-worker elapsed times and may exceed wall time.
     */
    const auto      elapsed = Clock::now() - start;
    Clock::duration allocation{};
    for (const auto sample : samples) {
        allocation += sample;
    }
    const auto stats = heap ? heap->Stats() : Statistics{};
    if (heap && (stats.reclaimed_ + stats.recycled_ != workers * width * rounds ||
                 stats.reserved_bytes_ || (mode != "batch" && stats.recycled_))) {
        return 1;
    }
    std::printf(
        "%.9f %.9f %llu %llu\n",
        std::chrono::duration<double>(elapsed).count(),
        std::chrono::duration<double>(allocation).count(),
        static_cast<unsigned long long>(stats.cycles_),
        static_cast<unsigned long long>(stats.recycled_));
    return 0;
}
