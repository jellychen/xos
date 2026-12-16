/**
 * @file workspace-perf.cc
 * @brief Paired concurrency traces on independent files and shared physical volumes.
 */

#include <components/strata/fs/dev.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <random>
#include <thread>

namespace {

using namespace XOS::Strata;
using Clock = std::chrono::steady_clock;
using Path  = std::filesystem::path;
using Bytes = std::vector<unsigned char>;
using Id    = std::int64_t;

constexpr unsigned kFiles = 8, kBlock = 4096, kLength = 1 << 20, kWrites = 8192, kMax = 4;

/**
 * @brief Abort before reporting an unchecked measurement.
 * @param ok Expected invariant.
 * @param line Source location.
 */
void Check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "workspace-perf:%d errno=%d\n", line, errno);
        std::abort();
    }
}

#define STRATA_CHECK(expr) Check((expr), __LINE__)
#define STRATA_OK(expr) STRATA_CHECK((expr) == Dev::Status::SUCCESS)

/**
 * @brief Reference data and handles private to one client.
 */
struct Client {
    Volume                        volume_;
    Bytes                         original_, edited_, writes_, actual_;
    std::array<int, kFiles>       descriptors_{};
    std::array<unsigned, kWrites> offsets_{};
    std::array<double, kWrites>   delays_{};
    Id                            before_ = 0, after_ = 0;

    /**
     * @brief Build an independent expected image before entering a timed region.
     * @param seed Reused between the two layouts.
     */
    void Prepare(unsigned seed) {
        original_.resize(kFiles * kLength);
        actual_.resize(original_.size());
        writes_.resize(kWrites * kBlock);
        std::mt19937 random(seed);
        for (auto* bytes : {&original_, &writes_}) {
            for (std::size_t i = 0; i < bytes->size(); i += 4) {
                const auto word = static_cast<std::uint32_t>(random());
                std::memcpy(bytes->data() + i, &word, 4);
            }
        }
        edited_ = original_;
        for (unsigned i = 0; i < kWrites; ++i) {
            offsets_[i] = (random() % (kLength / kBlock)) * kBlock;
            std::memcpy(
                edited_.data() + (i % kFiles) * kLength + offsets_[i],
                writes_.data() + i * kBlock,
                kBlock);
        }
    }

    /**
     * @brief Check both historical images and the currently selected bytes.
     * @param rolled True after restoring the original workspace.
     */
    void Verify(bool rolled) {
        Bytes data;
        for (unsigned i = 0; i < kFiles; ++i) {
            const auto name  = "/" + std::to_string(i);
            const auto match = [&](const Bytes& model) {
                return data.size() == kLength &&
                       !std::memcmp(data.data(), model.data() + i * kLength, kLength);
            };
            STRATA_CHECK(volume_.ReadFile(name, data) == 0 && match(rolled ? original_ : edited_));
            STRATA_CHECK(volume_.ReadFileVersion(name, before_, data) == 0 && match(original_));
            STRATA_CHECK(volume_.ReadFileVersion(name, after_, data) == 0 && match(edited_));
        }
        STRATA_CHECK(volume_.VerifyStorage() == 0);
    }
};

/**
 * @brief Start every client at one gate and measure until the last completion.
 * @param clients Preconfigured workspace clients.
 * @param count Number of clients to start.
 * @param action Per-client trace without fixture construction.
 * @return Wall time in milliseconds, excluding thread startup.
 */
template <class Action>
double Parallel(Client* clients, unsigned count, const Action& action) {
    std::atomic<unsigned>               ready{0};
    std::atomic<bool>                   start{false};
    std::array<std::thread, kMax>       workers;
    std::array<Clock::time_point, kMax> ends{};
    for (unsigned i = 0; i < count; ++i) {
        workers[i] = std::thread([&, i] {
            ready.fetch_add(1, std::memory_order_release);
            start.wait(false, std::memory_order_acquire);
            action(clients[i]);
            ends[i] = Clock::now();
        });
    }
    while (ready.load(std::memory_order_acquire) < count) {
        std::this_thread::yield();
    }
    const auto begin = Clock::now();
    start.store(true, std::memory_order_release);
    start.notify_all();
    for (unsigned i = 0; i < count; ++i) {
        workers[i].join();
    }
    return std::chrono::duration<double, std::milli>(
               *std::max_element(ends.begin(), ends.end()) - begin)
        .count();
}

/**
 * @brief Measure the same per-client work with matching total cache limits under pressure.
 * @param root Fresh private directory.
 * @param trial Reproducible input sequence.
 * @param count Concurrent workspaces.
 * @param shared True for one physical volume.
 * @param pressure Limit decoded bytes to one MiB per client in aggregate.
 */
void Run(const Path& root, unsigned trial, unsigned count, bool shared, bool pressure) {
    STRATA_CHECK(std::filesystem::create_directory(root));
    Dev::WorkspaceVolume directory;
    Options              options;
    if (pressure && !shared) {
        options.cache_bytes_ = 1 << 20;
    }
    const auto limit = pressure ? static_cast<Id>(count) << 20 : Options::default_cache_bytes_;
    if (shared) {
        STRATA_OK(directory.Open(root / "all", limit));
    }
    std::array<Client, kMax> clients;
    for (unsigned i = 0; i < count; ++i) {
        auto& client = clients[i];
        client.Prepare(7811 + 71 * trial + i);
        const auto name = std::to_string(i);
        if (shared) {
            STRATA_OK(directory.CreateWorkspace(name, client.volume_, options));
        } else {
            STRATA_CHECK(client.volume_.Attach(root / name, options) == 0);
        }
        for (unsigned j = 0; j < kFiles; ++j) {
            client.descriptors_[j] = client.volume_.Open("/" + std::to_string(j), O_CREAT | O_RDWR);
            STRATA_CHECK(client.descriptors_[j] >= 0);
        }
    }

    const auto sequential = Parallel(clients.data(), count, [](Client& c) {
        for (unsigned i = 0; i < kFiles; ++i) {
            STRATA_CHECK(
                c.volume_.Pwrite(c.descriptors_[i], c.original_.data() + i * kLength, kLength, 0) ==
                kLength);
        }
        STRATA_CHECK(c.volume_.Flush() == 0);
    });
    const auto capture    = Parallel(clients.data(), count, [](Client& c) {
        STRATA_CHECK(c.volume_.CreateSnapshot(c.before_) == 0);
    });
    const auto reads      = Parallel(clients.data(), count, [](Client& c) {
        for (unsigned i = 0; i < kFiles; ++i) {
            STRATA_CHECK(
                c.volume_.Pread(c.descriptors_[i], c.actual_.data() + i * kLength, kLength, 0) ==
                kLength);
        }
    });
    for (unsigned i = 0; i < count; ++i) {
        STRATA_CHECK(clients[i].actual_ == clients[i].original_);
    }
    const auto front = Parallel(clients.data(), count, [](Client& c) {
        for (unsigned i = 0; i < kWrites; ++i) {
            const auto begin = Clock::now();
            STRATA_CHECK(
                c.volume_.Pwrite(
                    c.descriptors_[i % kFiles],
                    c.writes_.data() + i * kBlock,
                    kBlock,
                    c.offsets_[i]) == kBlock);
            c.delays_[i] = std::chrono::duration<double, std::micro>(Clock::now() - begin).count();
        }
    });
    const auto flush =
        Parallel(clients.data(), count, [](Client& c) { STRATA_CHECK(c.volume_.Flush() == 0); });
    const auto random = Parallel(clients.data(), count, [](Client& c) {
        for (unsigned i = 0; i < kWrites; ++i) {
            const auto file   = i % kFiles;
            const auto offset = c.offsets_[i];
            auto*      data   = c.actual_.data() + file * kLength + offset;
            STRATA_CHECK(c.volume_.Pread(c.descriptors_[file], data, kBlock, offset) == kBlock);
        }
    });

    std::vector<double> delays;
    for (unsigned i = 0; i < count; ++i) {
        auto& client = clients[i];
        STRATA_CHECK(client.actual_ == client.edited_);
        for (auto fd : client.descriptors_) {
            STRATA_CHECK(client.volume_.Close(fd) == 0);
        }
        delays.insert(delays.end(), client.delays_.begin(), client.delays_.end());
        STRATA_CHECK(client.volume_.CreateSnapshot(client.after_) == 0);
        client.Verify(false);
    }
    std::sort(delays.begin(), delays.end());
    const auto rollback = Parallel(
        clients.data(), count, [](Client& c) { STRATA_CHECK(c.volume_.Rollback(c.before_) == 0); });
    const auto gc = Clock::now();
    if (shared) {
        STRATA_OK(directory.TriggerGc());
        STRATA_OK(directory.WaitForGc());
    } else {
        for (unsigned i = 0; i < count; ++i) {
            STRATA_CHECK(clients[i].volume_.TriggerGc() == 0);
        }
        for (unsigned i = 0; i < count; ++i) {
            STRATA_CHECK(clients[i].volume_.WaitForGc() == 0);
        }
    }
    const auto maintenance = std::chrono::duration<double, std::milli>(Clock::now() - gc).count();
    STRATA_CHECK(directory.CacheReserved() <= limit);
    for (unsigned i = 0; i < count; ++i) {
        clients[i].Verify(true);
        STRATA_CHECK(clients[i].volume_.Shutdown() == 0);
    }
    if (shared) {
        STRATA_OK(directory.Shutdown());
        STRATA_OK(directory.Open(root / "all", limit));
    }
    for (unsigned i = 0; i < count; ++i) {
        Client     recovered;
        const auto name = std::to_string(i);
        if (shared) {
            STRATA_OK(directory.OpenWorkspace(name, recovered.volume_));
        } else {
            STRATA_CHECK(recovered.volume_.Attach(root / name, options) == 0);
        }
        std::swap(recovered.original_, clients[i].original_);
        std::swap(recovered.edited_, clients[i].edited_);
        recovered.before_ = clients[i].before_;
        recovered.after_  = clients[i].after_;
        recovered.Verify(true);
        STRATA_CHECK(recovered.volume_.Shutdown() == 0);
    }
    if (shared) {
        STRATA_OK(directory.Shutdown());
    }
    STRATA_CHECK(std::filesystem::remove_all(root) > 0);

    const double operations = 1000.0 * count * kWrites;
    const double size       = 1000.0 * count * kFiles;
    std::printf(
        "%u,%u,%s,%s,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,pass\n",
        trial,
        count,
        shared ? "shared" : "separate",
        pressure ? "pressure" : "default",
        size / sequential,
        size / reads,
        operations / front,
        operations / (front + flush),
        operations / random,
        delays[(delays.size() * 99 + 99) / 100 - 1],
        delays.back(),
        flush,
        capture,
        rollback,
        maintenance);
    std::fflush(stdout);
}

}

/**
 * @brief Alternate the storage layout order on every paired run.
 * @param argc Number of arguments.
 * @param argv Optional number of repetitions.
 * @return Zero only after exact byte comparisons and cleanup.
 */
int main(int argc, char** argv) {
    const unsigned trials = argc == 2 ? static_cast<unsigned>(std::atoi(argv[1])) : 6;
    STRATA_CHECK(trials && trials <= 100);
    const auto root = std::filesystem::temp_directory_path() /
                      ("strata-workspace-perf-" + std::to_string(std::random_device{}()));
    std::puts(
        "trial,clients,layout,budget,seq_write_flush_mib_s,seq_read_mib_s,write_s,write_flush_s,"
        "read_s,p99_us,max_us,flush_ms,snapshot_ms,rollback_ms,gc_ms,check");
    for (unsigned i = 1; i <= trials; ++i) {
        for (unsigned count : {1U, kMax}) {
            for (bool pressure : {false, true}) {
                for (bool first : {true, false}) {
                    Run(root, i, count, first == (i % 2 == 0), pressure);
                }
            }
        }
    }
}
