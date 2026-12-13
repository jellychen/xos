/**
 * @file cpu.cc
 * @brief Measures process CPU and elapsed time for GC scheduling and tracing workloads.
 */

#include "graph.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string_view>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace {

using Fixture::Node;
using namespace XOS::Memora;

/**
 * @brief Returns accumulated process CPU across application and collector threads.
 * @return Seconds of kernel and user time, or a negative value if unavailable.
 */
double CpuSeconds() noexcept {
#if defined(_WIN32)

    /*
     * The Windows CRT clock measures elapsed time. Query process counters directly.
     */
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
        return -1.0;
    }

    /*
     * Convert the two 100-nanosecond counters without assuming structure alignment.
     */
    const auto ticks = [](const FILETIME& time) {
        return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
    };
    return static_cast<double>(ticks(kernel) + ticks(user)) / 10000000.0;
#else

    /*
     * Only differences within this short benchmark are used.
     */
    const auto ticks = std::clock();
    return ticks == static_cast<std::clock_t>(-1) ? -1.0
                                                  : static_cast<double>(ticks) / CLOCKS_PER_SEC;
#endif
}

/**
 * @brief Places a single live root in each group of 2048 allocations.
 * @param gc Active builder.
 * @param roots Root slots retained until verification.
 */
void BuildSparse(Thread& gc, Batch<Node>& roots) {
    for (std::size_t i = 0; i < roots.Capacity(); ++i) {
        if (!roots.Emplace(i)) {
            std::abort();
        }

        /*
         * The first warmup sweep removes all padding nodes.
         */
        for (std::size_t j = 1; j < 2048; ++j) {
            if (!gc.Make<Node>(j)) {
                std::abort();
            }
        }
    }
}

/**
 * @brief Reads one shared handle from independent attachments and checks the payload.
 * @param heap Heap of every participant.
 * @param handle Shared reference kept alive through the joins.
 * @param workers Number of concurrent readers.
 * @param count Reads performed by each reader.
 * @throws std::system_error if a reader cannot be created.
 */
template <bool WeakReference>
void ReadShared(
    Heap&                              heap,
    const Handle<Node, WeakReference>& handle,
    std::size_t                        workers,
    std::size_t                        count) {
    /*
     * Count worker creation and joining in both CPU time and elapsed time.
     */
    std::vector<std::thread> readers;
    readers.reserve(workers);
    for (std::size_t i = 0; i < workers; ++i) {
        readers.emplace_back([&] {
            /*
             * Every reader must observe the same nonempty immutable payload.
             */
            Thread gc(heap);
            for (std::size_t j = 0; j < count; ++j) {
                /*
                 * Read a published child through the newly acquired thread-local root.
                 */
                auto local = handle.Lock(gc);
                if (!local || local.Read(&Node::value_) != 1) {
                    std::abort();
                }
            }
        });
    }
    for (auto& reader : readers) {
        reader.join();
    }
}

/**
 * @brief Runs fixed work without polling timers inside the hot loop.
 * @param gc Attachment for this process.
 * @param mode Workload name.
 * @param count Iterations or idle milliseconds.
 */
void Exercise(Thread& gc, std::string_view mode, std::size_t count) {
    if (mode == "idle") {
        gc.CallNative([count] { std::this_thread::sleep_for(std::chrono::milliseconds(count)); });
    } else if (mode == "native") {
        /*
         * Isolate the cost of repeatedly freezing a sole attachment.
         */
        for (std::size_t i = 0; i < count; ++i) {
            gc.CallNative([] {});
        }
    } else if (mode == "requests") {
        /*
         * No poll interrupts the burst. A final synchronous request waits for a fresh snapshot.
         */
        for (std::size_t i = 0; i < count; ++i) {
            gc.RequestCollection();
        }
        gc.Collect();
    } else {
        for (std::size_t i = 0; i < count; ++i) {
            gc.Collect();
        }
    }
}

}

/**
 * @brief Reports elapsed seconds, CPU seconds, cycle and helper counts, and span high water.
 * @param argc Argument count including the program name.
 * @param argv Mode, positive work count and reader count for shared handles.
 * @return Nonzero if the workload or the result is invalid.
 */
int main(int argc, char** argv) {
    if (argc != 3 && argc != 4) {
        return 2;
    }

    /*
     * Keep setup, verification and process startup outside the measured interval.
     */
    const std::string_view mode(argv[1]);
    const auto             count   = std::strtoull(argv[2], nullptr, 10);
    const bool             sparse  = mode == "sparse";
    const bool             dense   = mode == "dense";
    const bool             shared  = mode == "strong" || mode == "weak";
    const auto             workers = argc == 4 ? std::strtoull(argv[3], nullptr, 10) : 0;
    if (!count || count > 100000000 || (shared ? (!workers || workers > 64) : argc != 3) ||
        (!shared && !sparse && !dense && mode != "idle" && mode != "native" && mode != "requests" &&
         mode != "manual")) {
        return 2;
    }

    /*
     * Each shared handle resolves an atomic child edge, keeping the read observable.
     */
    const std::size_t depth = dense ? 8 : (shared ? 2 : 1);
    Heap              heap(128 * 1024 * 1024);
    Thread            gc(heap);
    auto              roots = gc.MakeBatch<Node>(sparse ? 128 : (dense ? 131072 : 1));
    if (!roots.Capacity()) {
        return 1;
    }
    if (sparse) {
        BuildSparse(gc, roots);
    } else {
        Fixture::BuildGraph(gc, roots, depth);
    }
    gc.Collect();
    gc.Collect();

    /*
     * Include all GC activity during the operation and wait for every requested cycle.
     */
    const auto before   = heap.Stats();
    const auto startCpu = CpuSeconds();
    const auto start    = std::chrono::steady_clock::now();
    if (shared) {
        /*
         * The batch keeps even the weak target live until verification.
         */
        const auto root = roots.Get(0);
        if (mode == "strong") {
            const Persistent<Node> handle(root);
            gc.CallNative([&] { ReadShared(heap, handle, workers, count); });
        } else {
            const Weak<Node> handle(root);
            gc.CallNative([&] { ReadShared(heap, handle, workers, count); });
        }
    } else {
        Exercise(gc, mode, count);
    }

    /*
     * Pause the timers before graph validation and destruction.
     */
    const auto elapsed = std::chrono::steady_clock::now() - start;
    const auto endCpu  = CpuSeconds();
    const auto after   = heap.Stats();
    const auto cycles  = after.cycles_ - before.cycles_;
    if (startCpu < 0 || endCpu < startCpu || after.live_ != roots.Size() * depth) {
        return 1;
    }
    if (shared || mode == "idle" || mode == "native") {
        if (cycles != 0) {
            return 1;
        }
    } else if (mode == "requests") {
        /*
         * Older libraries release the gate before choosing the synchronous goal and can need a
         * third snapshot. Enforce the tighter bound in the current regression suite.
         */
        if (cycles < 1 || cycles > 3) {
            return 1;
        }
    } else if (cycles != count) {
        return 1;
    }
    Fixture::VerifyGraph(roots, depth);
    std::printf(
        "%.9f %.9f %llu %llu %llu %zu\n",
        std::chrono::duration<double>(elapsed).count(),
        endCpu - startCpu,
        static_cast<unsigned long long>(cycles),
        static_cast<unsigned long long>(after.parallel_cycles_ - before.parallel_cycles_),
        static_cast<unsigned long long>(after.helper_blocks_ - before.helper_blocks_),
        after.peak_bytes_);
}
