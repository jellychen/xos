/**
 * @file db-bench.cc
 * @brief Measures common ORM operations against a private in-memory database.
 */

#include "../../../components/store/db/table.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

/**
 * @brief Record used in the timed SQLite operations.
 */
struct Entry {
    /**
     * @brief Row ID and label stored in the SQLite table.
     */
    std::int64_t id_ = 0;
    std::string  label_;
};

/**
 * @brief Measure batch writes, primary-key reads, and an ordered full scan.
 * @param count Number of rows written and read in each sample.
 * @return Process CPU milliseconds for the three operations in that order.
 */
std::array<double, 3> Measure(std::size_t count) {
    using namespace XOS::Db;

    auto       database = Database::OpenMemory();
    const auto entries =
        MakeTable(database, "entries", Column("id", &Entry::id_), Column("label", &Entry::label_));
    database.InitializeTables(entries);

    // Generate the input outside the measured interval.
    std::vector<Entry> input;
    input.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        input.push_back(Entry{.label_ = "benchmark entry " + std::to_string(index)});
    }

    const auto  beforeWrite  = std::clock();
    const auto  ids          = entries.InsertMany(input);
    const auto  beforeLookup = std::clock();
    std::size_t bytes        = 0;
    for (const auto id : ids) {
        bytes += entries.Find(id).value().label_.size();
    }
    const auto beforeSelect = std::clock();
    const auto rows         = entries.Select();
    const auto end          = std::clock();

    constexpr auto kClockError = static_cast<std::clock_t>(-1);
    if (rows.size() != count || bytes == 0 || beforeWrite == kClockError ||
        beforeLookup == kClockError || beforeSelect == kClockError || end == kClockError) {
        throw std::runtime_error("SQLite benchmark returned incomplete results");
    }
    constexpr double kMillisecondsPerTick = 1000.0 / CLOCKS_PER_SEC;
    return {
        (beforeLookup - beforeWrite) * kMillisecondsPerTick,
        (beforeSelect - beforeLookup) * kMillisecondsPerTick,
        (end - beforeSelect) * kMillisecondsPerTick};
}

}  // namespace

/**
 * @brief Print medians of repeated runs after one warm-up.
 * @return Zero if every timed workload completed successfully.
 */
int main() {
    constexpr std::size_t            kRowCount = 30000;
    constexpr std::size_t            kRuns     = 7;
    const std::array<const char*, 3> labels{"InsertMany", "Find", "Select"};
    try {
        static_cast<void>(Measure(kRowCount));
        std::array<std::array<double, kRuns>, labels.size()> timings{};
        for (std::size_t run = 0; run < kRuns; ++run) {
            const auto measured = Measure(kRowCount);
            for (std::size_t operation = 0; operation < labels.size(); ++operation) {
                timings[operation][run] = measured[operation];
            }
        }
        std::cout << kRowCount << " rows, CPU time, median of " << kRuns << " runs\n";
        for (std::size_t operation = 0; operation < labels.size(); ++operation) {
            auto& samples = timings[operation];
            std::sort(samples.begin(), samples.end());
            std::cout << labels[operation] << ' ' << std::fixed << std::setprecision(2)
                      << samples[kRuns / 2] << " ms\n";
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
