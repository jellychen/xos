/**
 * @file interrupt.cc
 * @brief Kill an isolated writer at random times and verify every retained generation.
 */

#include "backend.h"

#include <components/strata/fs/dev.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <numeric>
#include <random>
#include <thread>

#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {

using namespace XOS::Strata;
using Bytes = std::vector<unsigned char>;

/**
 * @brief One MiB per image. Later generations retain three quarters of the previous pages.
 */
constexpr int kBlock  = 4096;
constexpr int kPages  = 256;
constexpr int kLength = kBlock * kPages;

/**
 * @brief Abort a failed test without running the child volume destructor.
 * @param ok Expected result.
 * @param line Source line.
 */
void Check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "Interrupt test failed at line %d, errno %d\n", line, errno);
        std::abort();
    }
}

#define STRATA_VERIFY(expr) Check((expr), __LINE__)

/**
 * @brief Resolve the last generation which actually touched a logical page.
 * @param page Logical 4 KiB page. Page zero always identifies the live generation.
 * @param generation Candidate acknowledged generation.
 * @return Source generation for the independent byte model.
 */
int Source(int page, int generation) {
    if (!page || generation == 1) {
        return generation;
    }
    return std::max(1, generation - ((generation + 4 - page % 4) % 4));
}

/**
 * @brief Generate distinct deterministic bytes and store the generation in every page.
 * @param page Logical 4 KiB chunk.
 * @param generation Positive counter.
 * @param output Caller-owned page.
 */
void Fill(int page, int generation, unsigned char* output) {
    std::uint32_t state = generation * kPages + page;
    for (int i = 0; i < kBlock; ++i) {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        output[i] = static_cast<unsigned char>(state);
    }
    std::memcpy(output, &generation, sizeof(generation));
}

/**
 * @brief Reject mixtures of committed generations or damaged previously acknowledged data.
 * @param data Reopened file image.
 * @return Generation read from the first page.
 */
int Validate(const Bytes& data) {
    STRATA_VERIFY(data.size() == kLength);
    int generation = 0;
    std::memcpy(&generation, data.data(), sizeof(generation));
    STRATA_VERIFY(generation > 0 && generation <= 256);
    std::array<unsigned char, kBlock> expected;
    for (int page = 0; page < kPages; ++page) {
        Fill(page, Source(page, generation), expected.data());
        STRATA_VERIFY(std::memcmp(expected.data(), data.data() + page * kBlock, kBlock) == 0);
    }
    return generation;
}

/**
 * @brief Announce only durable generations over a pipe, independently of the tested volume.
 * @param file Disposable private volume.
 * @param channel Inherited notification descriptor.
 * @param seed Reproducible random write order and cache selection.
 */
[[noreturn]] void Writer(const char* file, int channel, int seed) {
    Options options                = TestOptions();
    options.writeback_interval_ms_ = 0;
    options.gc_interval_ms_        = 0;
    options.retention_             = 3;
    if (seed % 4 < 2) {
        options.metadata_checkpoint_bytes_ = 16384;
    }
    if (seed % 2) {
        options.cache_bytes_ = 0;
    }
    Volume volume;
    STRATA_VERIFY(volume.Attach(file, options) == 0);
    auto fd = volume.Open("/live", O_CREAT | O_RDWR);
    STRATA_VERIFY(fd >= 0 && volume.Ftruncate(fd, kLength) == 0);
    Bytes warm;
    STRATA_VERIFY(volume.ReadFile("/live", warm) == 0);
    std::mt19937            random(seed);
    std::array<int, kPages> pages;
    std::iota(pages.begin(), pages.end(), 0);
    std::array<unsigned char, kBlock> input;
    for (int gen = 1; gen <= 256; ++gen) {
        std::shuffle(pages.begin(), pages.end(), random);
        for (int page : pages) {
            if (Source(page, gen) != gen) {
                continue;
            }
            Fill(page, gen, input.data());
            if (page % 7 == 0) {
                /*
                 * An older overlapping patch must never survive the final replacement.
                 */
                STRATA_VERIFY(volume.Pwrite(fd, "early", 5, page * kBlock + 5) == 5);
            }
            STRATA_VERIFY(volume.Pwrite(fd, input.data(), kBlock, page * kBlock) == kBlock);
        }
        STRATA_VERIFY(volume.Flush() == 0);
        std::int64_t version = 0;
        STRATA_VERIFY(volume.CreateSnapshot(version, "checkpoint") == 0);
        STRATA_VERIFY(write(channel, &gen, sizeof(gen)) == sizeof(gen));
        if (gen % 2 == 0) {
            STRATA_VERIFY(volume.TriggerMaintenance() == 0 && volume.WaitForMaintenance() == 0);
        }
    }
    std::_Exit(2);
}

/**
 * @brief Interrupt one child and check the live file and the retained snapshot sequence.
 * @param program Absolute executable path.
 * @param file Private main file path.
 * @param trial Sample index.
 * @param random Delay and generation selector.
 */
void Run(
    const std::filesystem::path& program,
    const std::filesystem::path& file,
    int                          trial,
    std::mt19937&                random) {
    int channel[2];
    STRATA_VERIFY(pipe(channel) == 0);
    auto descriptor = std::to_string(channel[1]);
    auto seed       = std::to_string(1011 + trial);
    auto pid        = fork();
    STRATA_VERIFY(pid >= 0);
    if (!pid) {
        close(channel[0]);
        execl(
            program.c_str(),
            program.c_str(),
            file.c_str(),
            descriptor.c_str(),
            seed.c_str(),
            static_cast<char*>(nullptr));
        std::_Exit(127);
    }

    /*
     * Only terminate the test-owned child after it has confirmed at least one
     * durable image. Use a real signal, independent of the VFS injection tests.
     */
    STRATA_VERIFY(close(channel[1]) == 0);
    const int count     = 1 + random() % 6;
    int       confirmed = 0;
    for (int i = 1; i <= count; ++i) {
        STRATA_VERIFY(read(channel[0], &confirmed, sizeof(confirmed)) == sizeof(confirmed));
        STRATA_VERIFY(confirmed == i);
    }
    int delay = random() % 75001;
    std::this_thread::sleep_for(std::chrono::microseconds(delay));
    STRATA_VERIFY(kill(pid, SIGKILL) == 0);
    int status = 0;
    STRATA_VERIFY(
        waitpid(pid, &status, 0) == pid && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
    STRATA_VERIFY(close(channel[0]) == 0);

    Volume recovered;
    Bytes  data;
    STRATA_VERIFY(
        recovered.Attach(file, TestOptions()) == 0 && recovered.ReadFile("/live", data) == 0);
    int live = Validate(data);
    STRATA_VERIFY(live >= confirmed);
    std::vector<Snapshot> views;
    STRATA_VERIFY(recovered.Snapshots(views) == 0 && !views.empty() && views.size() <= 3);
    int newest = 0;
    for (std::size_t i = 0; i < views.size(); ++i) {
        STRATA_VERIFY(
            recovered.PreadVersion("/live", views[i].version_, data.data(), kLength, 0) == kLength);
        int generation = Validate(data);
        if (!i) {
            newest = generation;
            STRATA_VERIFY(newest >= confirmed && newest <= live && live - newest <= 1);
        }
        STRATA_VERIFY(generation == newest - static_cast<int>(i));
    }
    /*
     * Rebuild free space before selecting the oldest surviving view. Reopen
     * that choice, then roll forward and confirm that GC kept all dependencies.
     */
    STRATA_VERIFY(views.size() == static_cast<std::size_t>(std::min(3, newest)));
    STRATA_VERIFY(recovered.VerifyStorage() == 0);
    STRATA_VERIFY(recovered.TriggerMaintenance() == 0 && recovered.WaitForMaintenance() == 0);
    STRATA_VERIFY(recovered.Rollback(views.back().version_) == 0);
    STRATA_VERIFY(recovered.Shutdown() == 0 && recovered.CanExit());
    Volume selected;
    STRATA_VERIFY(selected.Attach(file, TestOptions()) == 0);
    STRATA_VERIFY(
        selected.ReadFile("/live", data) == 0 &&
        Validate(data) == newest - static_cast<int>(views.size()) + 1);
    STRATA_VERIFY(selected.Rollback(views.front().version_) == 0);
    STRATA_VERIFY(selected.ReadFile("/live", data) == 0 && Validate(data) == newest);
    STRATA_VERIFY(selected.VerifyStorage() == 0);
    STRATA_VERIFY(selected.Shutdown() == 0 && selected.CanExit());
    std::printf(
        "interrupt %d %d %d %d %d %zu\n", trial, delay, confirmed, live, newest, views.size());
    std::fflush(stdout);
}

}

/**
 * @brief Start test-only child writers on fresh volume paths.
 * @param argc Argument count.
 * @param argv Optional trial count, or private child path, descriptor and seed.
 * @return Zero after all randomized restarts are verified.
 */
int main(int argc, char** argv) {
    if (argc == 4) {
        Writer(argv[1], std::atoi(argv[2]), std::atoi(argv[3]));
    }
    STRATA_VERIFY(argc == 1 || argc == 2);
    const int trials = argc == 2 ? std::atoi(argv[1]) : 50;
    STRATA_VERIFY(trials > 0 && trials <= 10000);
    auto program = std::filesystem::absolute(argv[0]);
    auto root    = std::filesystem::temp_directory_path() /
                   ("strata-interrupt-" + std::to_string(std::random_device{}()));
    STRATA_VERIFY(std::filesystem::create_directory(root));
    std::mt19937 random(9987);
    for (int trial = 1; trial <= trials; ++trial) {
        const auto path = root / std::to_string(trial);
        Run(program, path, trial, random);
        STRATA_VERIFY(std::filesystem::remove(path));
    }
    STRATA_VERIFY(std::filesystem::remove_all(root) > 0);
    return 0;
}
