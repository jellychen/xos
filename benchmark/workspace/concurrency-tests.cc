/**
 * @file concurrency-tests.cc
 * @brief Exercises simultaneous I/O, binding publication and copying on a shared instance.
 */

#include "check.h"
#include "../../components/workspace/workspace.h"
#include "../../common/files/temporary-directory.h"

#include <array>
#include <atomic>
#include <barrier>
#include <cstdio>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>

namespace {

/**
 * @brief Use the public workspace API for both setup and verification.
 */
using XOS::Workspace;

/**
 * @brief Race exclusive creation while operating on independent filenames.
 * @param space Shared live instance whose root stays fixed.
 * @throws std::exception On thread startup, fixture or assertion failure.
 */
void CheckWriters(const Workspace& space) {
    /*
     * Start each worker together. The first open must create a shared missing parent.
     * Workers report failures after joining so the fixture outlives every handle.
     */
    constexpr std::size_t              kWorkers = 8;
    std::atomic<unsigned>              winners  = 0;
    std::atomic<bool>                  valid    = true;
    std::barrier                       start(kWorkers);
    std::array<std::jthread, kWorkers> workers;
    for (std::size_t index = 0; index < kWorkers; ++index) {
        workers[index] = std::jthread([&, index] {
            start.arrive_and_wait();
            const auto claim = space.CreateEmptyFile("shared/claim");
            if (claim) {
                ++winners;
            } else if (claim.GetError() != std::errc::file_exists) {
                valid = false;
            }

            /*
             * All threads share an instance and parent but own distinct files.
             */
            const auto name = std::to_string(index);
            const auto path = "shared/" + name;
            if (!space.WriteText(path, name) || !space.AppendText(path, name)) {
                valid = false;
                return;
            }
            const auto text = space.ReadText(path);
            if (!text || text.GetValue() != name + name) {
                valid = false;
            }
        });
    }
    for (auto& worker : workers) {
        worker.join();
    }
    WORKSPACE_CHECK(valid && winners == 1);
    WORKSPACE_CHECK(space.GetChildCount("shared").GetValue() == kWorkers + 1);
}

/**
 * @brief Detect operations that resolve a source and destination against different roots.
 * @param first First binding with its own marker files.
 * @param second Another binding with different marker contents.
 * @throws std::exception On thread startup, fixture or assertion failure.
 */
void CheckRebinding(const Workspace& first, const Workspace& second) {
    /*
     * Both names agree within each directory and differ across the two directories.
     */
    WORKSPACE_CHECK(first.WriteText("left", "a"));
    WORKSPACE_CHECK(first.WriteText("right", "a"));
    WORKSPACE_CHECK(second.WriteText("left", "b"));
    WORKSPACE_CHECK(second.WriteText("right", "b"));
    const auto firstRoot  = first.GetRoot();
    const auto secondRoot = second.GetRoot();
    Workspace  active     = first;
    const auto saved      = active.GetRoot();
    static_assert(!std::is_reference_v<decltype(active.GetRoot())>);

    /*
     * Keep publishing while both readers are active. A reset may leave an operation
     * unbound at entry, but it cannot change either half of a successful operation.
     */
    constexpr unsigned kIterations = 128;
    std::atomic<bool>  valid       = true;
    std::barrier       start(3);
    std::jthread       publisher([&](std::stop_token stop) {
        start.arrive_and_wait();
        while (!stop.stop_requested()) {
            if (!active.SetRoot(secondRoot, false)) {
                valid = false;
                return;
            }
            active.Reset();
            active = first;
        }
    });
    std::jthread       reader([&] {
        start.arrive_and_wait();
        for (unsigned i = 0; i < kIterations; ++i) {
            const auto equal = active.CompareFiles("left", "right");
            if (equal ? !equal.GetValue() : equal.GetError() != std::errc::bad_file_descriptor) {
                valid = false;
                return;
            }

            /*
             * A retained instance and an owned path survive any subsequent publication.
             */
            const Workspace copy = active;
            const auto      root = copy.GetRoot();
            if (!root.empty()) {
                const auto info = copy.GetFileInfo("left");
                if ((root != firstRoot && root != secondRoot) || !info ||
                    info.GetValue().absolute_path_ != root / "left" ||
                    info.GetValue().relative_path_ != "left") {
                    valid = false;
                    return;
                }
            }
        }
    });
    start.arrive_and_wait();
    unsigned copied = 0;
    for (unsigned i = 0; i < kIterations; ++i) {
        const auto result = active.CopyFileTo("left", std::to_string(i));
        if (result) {
            ++copied;
        } else if (result.GetError() != std::errc::bad_file_descriptor) {
            valid = false;
        }
    }
    reader.join();
    publisher.request_stop();
    publisher.join();
    WORKSPACE_CHECK(valid && copied > 0);
    WORKSPACE_CHECK(saved == firstRoot);

    /*
     * Each produced file must have originated in the same directory where it landed.
     */
    unsigned verified = 0;
    for (const auto* space : {&first, &second}) {
        for (unsigned i = 0; i < kIterations; ++i) {
            const auto name = std::to_string(i);
            if (space->Exists(name).GetValue()) {
                WORKSPACE_CHECK(space->CompareFiles("left", name).GetValue());
                ++verified;
            }
        }
    }
    WORKSPACE_CHECK(verified == copied);
}

/**
 * @brief Rebind from another thread while a synchronous reader callback is running.
 * @param first Initial workspace supplying the entire stream.
 * @param second Destination for operations that begin after publication.
 * @throws std::exception On fixture or assertion failure.
 */
void CheckReaderCallback(const Workspace& first, const Workspace& second) {
    /*
     * Joining inside the first callback requires the publisher to make progress
     * without waiting for the outer read to release a workspace lock.
     */
    Workspace active = first;
    WORKSPACE_CHECK(first.WriteText("stream", "original"));
    WORKSPACE_CHECK(second.WriteText("stream", "changed"));
    std::string bytes;
    const auto  read = active.ReadChunks(
        "stream",
        [&](std::span<const std::uint8_t> chunk) {
            if (bytes.empty()) {
                std::jthread publisher([&] { active = second; });
                publisher.join();
                WORKSPACE_CHECK(active.ReadText("stream").GetValue() == "changed");
            }
            bytes.append(reinterpret_cast<const char*>(chunk.data()), chunk.size());
            return true;
        },
        1);
    WORKSPACE_CHECK(read && bytes == "original");
    WORKSPACE_CHECK(active.GetRoot() == second.GetRoot());
}

/**
 * @brief Confirm that ownership transfers publish a complete binding.
 * @param source Bound instance to copy before moving.
 * @throws std::exception On assertion failure.
 */
void CheckMoves(const Workspace& source) {
    /*
     * Neither move should release the independent source binding.
     */
    Workspace copy(source);
    Workspace moved(std::move(copy));
    WORKSPACE_CHECK(!copy.HasRoot() && moved.ValidateRoot());
    copy = std::move(moved);
    WORKSPACE_CHECK(!moved.HasRoot() && copy.ValidateRoot());
    WORKSPACE_CHECK(copy.GetRoot() == source.GetRoot());
}

}

/**
 * @brief Run isolated shared-instance tests and release all temporary data.
 * @return Zero on success, one on fixture or assertion failure.
 */
int main() {
    try {
        /*
         * Destroy all workers before cleaning the fixture.
         */
        auto fixture = XOS::Common::TemporaryDirectory::Create().GetValue();
        auto first   = Workspace::Open(fixture.Path() / "first").GetValue();
        auto second  = Workspace::Open(fixture.Path() / "longer-second").GetValue();
        CheckMoves(first);
        CheckWriters(first);
        CheckRebinding(first, second);
        CheckReaderCallback(first, second);
        WORKSPACE_CHECK(!fixture.Remove());
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
