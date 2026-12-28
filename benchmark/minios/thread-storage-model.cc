/**
 * @file thread-storage-model.cc
 * @brief Exercises the native compiler TLS resolver with tracked allocations and real peers.
 */

#include "user/thread-variable.h"

#include <array>
#include <barrier>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>

#include <sys/wait.h>
#include <unistd.h>

using XOS::MiniOS::Detail::ThreadVariable;

/**
 * @brief Invokes the production resolver under a test-specific link name.
 * @param variable Mutable compiler descriptor shared between test workers.
 * @return Calling thread's private object.
 */
extern "C" void* MiniOSResolve(ThreadVariable* variable) noexcept;

/**
 * @brief Runs the production release hook before reusing a simulated prefix.
 */
extern "C" void MiniOSReleaseStaticTls() noexcept;

namespace {

constexpr unsigned kThreads = 16;
constexpr unsigned kCells   = 64;
constexpr unsigned kRounds  = 32;
constexpr unsigned kInitial = 54321;

/*
 * Each worker owns one native prefix, a count of outstanding blocks and
 * its own allocation sequence. A zero failure index lets every call run.
 */
alignas(64) thread_local unsigned char g_prefix[320]{};
thread_local unsigned g_live{};
thread_local unsigned g_attempts{};
thread_local unsigned g_failure{};

/**
 * @brief Exits immediately on an invariant violation, even inside a worker.
 * @param condition Required property.
 */
void Check(bool condition) noexcept {
    if (!condition) {
        _exit(1);
    }
}

}  // namespace

/**
 * @brief Supplies independent cleared prefixes without replacing host errno.
 * @return Address corresponding to the native thread register.
 */
extern "C" int* MiniOSErrno() noexcept {
    return reinterpret_cast<int*>(g_prefix);
}

/**
 * @brief Counts private blocks and fails a selected allocation before publication.
 * @param result Receives aligned storage on success.
 * @param alignment Power-of-two alignment.
 * @param size Requested size in bytes.
 * @return Zero on success or a nonzero failure code.
 */
extern "C" int MiniOSAligned(void** result, size_t alignment, size_t size) noexcept {
    if (++g_attempts == g_failure) {
        return 1;
    }
    const int status = posix_memalign(result, alignment, size);
    g_live += status == 0;
    return status;
}

/**
 * @brief Counts initial allocation of the expanded index as a new block.
 * @param previous Null for the first expansion.
 * @param size Byte count for the new index.
 * @return Resized storage or null on the selected failure.
 */
extern "C" void* MiniOSResize(void* previous, size_t size) noexcept {
    if (++g_attempts == g_failure) {
        return nullptr;
    }
    const bool fresh  = previous == nullptr;
    auto*      result = realloc(previous, size);
    g_live += fresh && result;
    return result;
}

/**
 * @brief Checks that a private allocation is released exactly once.
 * @param memory Storage from one of the two allocation functions.
 */
extern "C" void MiniOSRelease(void* memory) noexcept {
    if (memory) {
        Check(g_live != 0);
        --g_live;
        free(memory);
    }
}

namespace {

/**
 * @brief Confirms a single small block, stable addresses and all three failure paths.
 */
void Allocation() noexcept {
    ThreadVariable cells[9]{};
    for (auto& cell : cells) {
        cell = {sizeof(unsigned), alignof(unsigned), 0, &kInitial};
    }
    cells[8].alignment_ = 256;
    for (unsigned attempt = 1; attempt <= 3; ++attempt) {
        const auto child = fork();
        if (!child) {
            g_failure = attempt;
            for (auto& cell : cells) {
                MiniOSResolve(&cell);
            }
            _exit(2);
        }
        int status{};
        Check(
            child > 0 && waitpid(child, &status, 0) == child && WIFEXITED(status) &&
            WEXITSTATUS(status) == 127);
    }
    auto* first = MiniOSResolve(cells);
    for (unsigned i = 0; i < 8; ++i) {
        Check(*static_cast<unsigned*>(MiniOSResolve(cells + i)) == kInitial);
    }
    Check(g_attempts == 1 && g_live == 1);
    auto* ninth = MiniOSResolve(cells + 8);
    Check(
        reinterpret_cast<uintptr_t>(ninth) % 256 == 0 && MiniOSResolve(cells) == first &&
        g_attempts == 3 && g_live == 3);
    MiniOSReleaseStaticTls();
    MiniOSReleaseStaticTls();
    Check(!g_live);
}

/**
 * @brief Races first access, repeated growth, cross-thread isolation and reclamation.
 */
void Stress() noexcept {
    std::array<ThreadVariable, kCells> variables{};
    std::array<std::thread, kThreads>  workers;
    std::barrier                       gate(kThreads);
    for (unsigned worker = 0; worker < kThreads; ++worker) {
        workers[worker] = std::thread([&, worker] {
            for (unsigned round = 0; round < kRounds; ++round) {
                if (!worker) {
                    for (unsigned i = 0; i < kCells; ++i) {
                        variables[i] = {
                            sizeof(unsigned), size_t{4} << (i % 7), 0, i % 2 ? &kInitial : nullptr};
                    }
                }
                gate.arrive_and_wait();
                std::array<unsigned*, kCells> saved{};
                for (unsigned i = 0; i < kCells; ++i) {
                    auto* cell = static_cast<unsigned*>(MiniOSResolve(&variables[i]));
                    Check(
                        reinterpret_cast<uintptr_t>(cell) % variables[i].alignment_ == 0 &&
                        *cell == (i % 2 ? kInitial : 0));
                    *cell    = worker * kCells + i + 1;
                    saved[i] = cell;
                }
                gate.arrive_and_wait();
                for (unsigned i = 0; i < kCells; ++i) {
                    Check(
                        MiniOSResolve(&variables[i]) == saved[i] &&
                        *saved[i] == worker * kCells + i + 1);
                }
                MiniOSReleaseStaticTls();
                Check(!g_live);
                gate.arrive_and_wait();
            }
        });
    }
    for (auto& worker : workers) {
        worker.join();
    }
}

}  // namespace

/**
 * @brief Runs failure injection before starting any worker threads.
 * @return Zero when both workloads complete.
 */
int main() {
    Allocation();
    Stress();
    std::printf(
        "compiler TLS: %u cells, %u threads, three allocation failures PASS\n",
        kRounds * kCells * kThreads,
        kThreads);
    return 0;
}
