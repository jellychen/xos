/**
 * @file db-workload-bench.cc
 * @brief Measures file-backed key lookups and concurrent read-then-write transactions.
 */

#include <common/functional/scope-exit.h>
#include <components/store/db/table.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <iomanip>
#include <iostream>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include <sqlite3.h>

namespace {

using namespace XOS::Db;
using Clock        = std::chrono::steady_clock;
using Milliseconds = std::chrono::duration<double, std::milli>;

/**
 * @brief Number of rows on disk and indexed keys read per timed sample.
 */
constexpr std::size_t kRowCount    = 250000;
constexpr std::size_t kLookupCount = 30000;

/**
 * @brief Number of simultaneous connections and committed transactions per worker.
 */
constexpr int kWriters         = 4;
constexpr int kWritesPerWorker = 100;

/**
 * @brief Record stored in the benchmark's indexed file-backed table.
 */
struct Entry {
    /**
     * @brief Row ID and text read from the SQLite payload.
     */
    std::int64_t id_ = 0;
    std::string  payload_;
};

/**
 * @brief Timings and retry count from one concurrent writer.
 */
class WriterResult {
public:

    /**
     * @brief Elapsed milliseconds per committed transaction and observed busy errors.
     */
    std::vector<double> latencies_;
    std::size_t         retries_ = 0;
};

/**
 * @brief Construct the benchmark's table mapping on an open connection.
 * @param database Connection to the benchmark database.
 * @return Typed table used for indexed lookups.
 */
auto MapEntries(Database& database) {
    return database.MapTable(
        "entries", Column("id", &Entry::id_), Column("payload", &Entry::payload_));
}

/**
 * @brief Create a WAL database with a data set larger than the default page cache.
 * @param file Fresh benchmark database path.
 */
void Seed(const std::filesystem::path& file) {
    Database   database(file, OpenOptions{.wal_ = true});
    const auto entries = MapEntries(database);
    database.InitializeTables(entries);
    database.Execute("CREATE TABLE counter(value INTEGER NOT NULL)");
    database.Execute("INSERT INTO counter VALUES (0)");

    constexpr std::size_t kSeedBatchSize = 4096;
    std::vector<Entry>    input(kSeedBatchSize, Entry{.payload_ = std::string(128, 'x')});
    for (std::size_t inserted = 0; inserted < kRowCount; inserted += kSeedBatchSize) {
        const auto count = std::min(kSeedBatchSize, kRowCount - inserted);
        static_cast<void>(entries.InsertMany(std::span(input).first(count)));
    }
    database.Flush();
}

/**
 * @brief Read a single integral result from SQLite.
 * @param row Current row in a scalar query.
 * @return The integer in the first column.
 */
std::int64_t Scalar(const Statement& row) {
    return row.Get<std::int64_t>(0);
}

/**
 * @brief Measure individually requested keys and one batched lookup over the same input.
 * @param file Path to the seeded WAL database.
 */
void MeasureLookups(const std::filesystem::path& file) {
    Database                  database(file, OpenOptions{.mode_ = OpenMode::READ_ONLY});
    const auto                entries = MapEntries(database);
    std::vector<std::int64_t> keys;
    keys.reserve(kLookupCount);
    std::mt19937                                generator(7532);
    std::uniform_int_distribution<std::int64_t> sample(1, kRowCount + kRowCount / 10);
    for (std::size_t index = 0; index < kLookupCount; ++index) {
        keys.push_back(sample(generator));
    }

    const auto single = [&] {
        std::int64_t checksum = 0;
        for (const auto key : keys) {
            if (const auto entry = entries.Find(key)) {
                checksum += entry->id_ + static_cast<std::int64_t>(entry->payload_.size());
            }
        }
        return checksum;
    };
    const auto batch = [&] {
        std::int64_t checksum = 0;
        for (const auto& entry : entries.FindMany(keys)) {
            if (entry) {
                checksum += entry->id_ + static_cast<std::int64_t>(entry->payload_.size());
            }
        }
        return checksum;
    };

    const auto expected = single();
    if (expected == 0 || batch() != expected) {
        throw std::runtime_error("Indexed lookup workloads returned different results");
    }

    constexpr int                               kSamples = 7;
    std::array<std::array<double, kSamples>, 3> timings{};
    const auto                                  snapshot = [&] {
        std::int64_t checksum = 0;
        database.InTransaction([&](Database&) { checksum = single(); });
        return checksum;
    };
    for (int run = 0; run < kSamples; ++run) {
        for (int order = 0; order < 3; ++order) {
            const int  mode     = (order + run) % 3;
            const auto start    = Clock::now();
            const auto checksum = mode == 0 ? single() : mode == 1 ? snapshot() : batch();
            timings[mode][run]  = Milliseconds(Clock::now() - start).count();
            if (checksum != expected) {
                throw std::runtime_error("Indexed lookup changed its result");
            }
        }
    }
    for (auto& values : timings) {
        std::sort(values.begin(), values.end());
    }
    std::cout << kRowCount << " file-backed rows, " << kLookupCount << " reads, median ms\n"
              << "Find outside transaction: " << timings[0][kSamples / 2] << '\n'
              << "Find in one read transaction: " << timings[1][kSamples / 2] << '\n'
              << "FindMany: " << timings[2][kSamples / 2] << '\n';
}

/**
 * @brief Increment a shared counter through a separate database connection.
 * @param file Database receiving transactions.
 * @param ready Gate shared by the benchmark's writers.
 * @param immediate Whether to reserve the SQLite writer before reading the counter.
 * @return Latencies for successful transactions, including time spent retrying.
 */
WriterResult RunWriter(
    const std::filesystem::path&    file,
    const std::shared_future<void>& ready,
    bool                            immediate) {
    Database connection(file);
    ready.get();

    WriterResult result;
    result.latencies_.reserve(kWritesPerWorker);
    const auto increment = [](Database& transaction) {
        const auto current = transaction.QueryOne("SELECT value FROM counter", Scalar).value();
        transaction.Execute("UPDATE counter SET value = ?", current + 1);
    };
    for (int write = 0; write < kWritesPerWorker; ++write) {
        const auto start = Clock::now();
        while (true) {
            try {
                if (immediate) {
                    connection.InWriteTransaction(increment);
                } else {
                    connection.InTransaction(increment);
                }
                break;
            } catch (const SqlError& error) {
                if (error.Code() != SQLITE_BUSY ||
                    Clock::now() - start > std::chrono::seconds(10)) {
                    throw;
                }
                // Repeat this benchmark transaction from a new snapshot.
                ++result.retries_;
                std::this_thread::sleep_for(std::chrono::microseconds(100));
            }
        }
        result.latencies_.push_back(Milliseconds(Clock::now() - start).count());
    }
    return result;
}

/**
 * @brief Measure throughput and latency percentiles for four contending writers.
 * @param file Database receiving the workload.
 * @param immediate Whether writers acquire a reservation before reading.
 */
void MeasureWriters(const std::filesystem::path& file, bool immediate) {
    Database observer(file);
    observer.Execute("UPDATE counter SET value = 0");

    std::vector<std::future<WriterResult>> writers;
    writers.reserve(kWriters);
    std::promise<void> gate;
    const auto         ready = gate.get_future().share();
    for (int writer = 0; writer < kWriters; ++writer) {
        writers.push_back(
            std::async(std::launch::async, RunWriter, std::cref(file), ready, immediate));
    }

    const auto start = Clock::now();
    gate.set_value();
    std::vector<double> latencies;
    latencies.reserve(kWriters * kWritesPerWorker);
    std::size_t retries = 0;
    for (auto& writer : writers) {
        auto result = writer.get();
        latencies.insert(latencies.end(), result.latencies_.begin(), result.latencies_.end());
        retries += result.retries_;
    }
    const double elapsed = Milliseconds(Clock::now() - start).count();
    if (observer.QueryOne("SELECT value FROM counter", Scalar) != kWriters * kWritesPerWorker) {
        throw std::runtime_error("Concurrent writers lost committed updates");
    }

    std::sort(latencies.begin(), latencies.end());
    const auto percentile = [&](std::size_t percent) {
        return latencies[(latencies.size() * percent + 99) / 100 - 1];
    };
    std::cout << (immediate ? "Immediate" : "Deferred") << " " << kWriters
              << "-writer WAL workload: " << 1000 * latencies.size() / elapsed << " commits/s, "
              << retries << " busy retries, P50 " << percentile(50) << " ms, P95 " << percentile(95)
              << " ms, P99 " << percentile(99) << " ms\n";
}

}  // namespace

/**
 * @brief Run the file-backed workload in a private temporary directory.
 * @return Zero when all timed workloads return correct results.
 */
int main() {
    try {
        const auto directory = std::filesystem::temp_directory_path() /
                               ("nxr-store-db-bench-" + std::to_string(std::random_device{}()));
        if (!std::filesystem::create_directory(directory)) {
            throw std::runtime_error("Could not reserve a database benchmark directory");
        }
        const XOS::Common::ScopeExit cleanup([&directory]() noexcept {
            std::error_code ignored;
            std::filesystem::remove_all(directory, ignored);
        });
        const auto                   file = directory / "workload.sqlite";
        Seed(file);
        std::cout << std::fixed << std::setprecision(2);
        MeasureLookups(file);
        MeasureWriters(file, false);
        MeasureWriters(file, true);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
