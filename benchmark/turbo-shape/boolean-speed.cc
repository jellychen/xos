/**
 * @file boolean-speed.cc
 * @brief Times isolated set operations on the same input pairs as the correctness suite.
 */

#include "boolean-shapes.h"

#include <array>
#include <chrono>
#include <cstdio>
#include <string>

namespace {
using namespace XOS::TS;
using namespace XOS::TS::Test;
using Clock = std::chrono::steady_clock;
using Times = std::array<std::chrono::nanoseconds, 5>;

/**
 * @brief Accumulates elapsed time without geometry setup, validation or adapter conversion.
 * @param id Generator index used for both the measured and reference runs.
 * @param totals Per-operation accumulated latency.
 * @return False when an operation cannot publish its boundary.
 */
bool MeasurePair(unsigned id, Times& totals) {
    auto [a, b] = StressPair(id);
    for (unsigned i = 0; i < totals.size(); ++i) {
        const auto              k = (i + id) % totals.size();
        std::vector<CsgPolygon> parts;
        const auto              start = Clock::now();
        const bool              valid = ComputeParts(*a, *b, parts, static_cast<Boolean>(k));
        const auto              end   = Clock::now();
        if (!valid) {
            std::fprintf(stderr, "Failed pair %u operation %zu\n", id, k);
            return false;
        }
        totals[k] += std::chrono::duration_cast<std::chrono::nanoseconds>(end - start);
    }

    return true;
}
}

/**
 * @brief Warms up the geometry kernel before measuring the selected pair count.
 * @param argc Argument count.
 * @param argv Optional pair count, defaulting to all fifty thousand pairs.
 * @return Zero if every timed operation succeeded.
 */
int main(int argc, char** argv) {
    const auto count = argc > 1 ? std::stoul(argv[1]) : 50000;
    if (!count || count > 50000) {
        return 2;
    }
    Times totals{};
    for (unsigned id = 0; id < 200; ++id) {
        if (!MeasurePair(id, totals)) {
            return 1;
        }
    }
    totals = {};
    for (unsigned id = 0; id < count; ++id) {
        if (!MeasurePair(id, totals)) {
            return 1;
        }
    }
    std::puts("operation,count,total_ns");
    for (size_t i = 0; i < totals.size(); ++i) {
        std::printf(
            "%zu,%lu,%lld\n",
            i,
            static_cast<unsigned long>(count),
            static_cast<long long>(totals[i].count()));
    }

    return 0;
}
