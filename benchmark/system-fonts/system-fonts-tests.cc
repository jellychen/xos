/**
 * @file system-fonts-tests.cc
 * @brief Exercises concurrent discovery, native file access and steady-state lookup.
 */

#include "../../components/system-fonts/system-fonts.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <thread>

namespace {

namespace Fonts = XOS::SystemFonts;

/**
 * @brief Starts concurrent readers before any thread has initialized the catalog.
 * @return True when every thread sees the same records and observes stable lookups.
 * @throws std::system_error If worker threads cannot be started.
 * @throws std::bad_alloc If thread storage cannot be allocated.
 */
[[nodiscard]] bool CheckReaders() {
    /*
     * Readers publish into distinct array elements. The main thread reads them after join.
     */
    std::array<std::thread, 8>        workers;
    std::array<const Fonts::Font*, 8> results{};
    std::atomic<unsigned>             ready{0};
    for (std::size_t i = 0; i < workers.size(); ++i) {
        workers[i] = std::thread([&, i] {
            /*
             * Race the first call to List() across all readers.
             */
            ++ready;
            while (ready.load() < workers.size()) {
                std::this_thread::yield();
            }

            /*
             * A valid catalog can be empty on a headless system.
             */
            const auto faces = Fonts::List();
            if (faces.empty()) {
                results[i] = faces.data();
                return;
            }

            /*
             * Hit and miss traffic must leave all borrowed records intact.
             */
            const auto& family   = faces.front().family_;
            const auto* expected = Fonts::Find(family);
            for (int round = 0; round < 10000; ++round) {
                if (!expected || Fonts::Find(family) != expected ||
                    &Fonts::GetPath(family) != &expected->path_ ||
                    Fonts::Find("XOS missing family 93852")) {
                    return;
                }
            }
            results[i] = faces.data();
        });
    }
    for (auto& worker : workers) {
        worker.join();
    }
    for (const auto* result : results) {
        if (result != Fonts::List().data()) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Reopens discovered paths and checks the published search keys.
 * @return True when every record references a readable local file and searchable family.
 * @throws std::bad_alloc If stream buffers cannot be allocated.
 */
[[nodiscard]] bool CheckFiles() {
    /*
     * Path order groups collection members, so each file needs only one open.
     */
    std::filesystem::path previous;
    for (const auto& face : Fonts::List()) {
        if (!face.path_.is_absolute() || !Fonts::Find(face.family_) ||
            (!face.full_name_.empty() && !Fonts::Find(face.full_name_)) ||
            (!face.postscript_name_.empty() && !Fonts::Find(face.postscript_name_))) {
            return false;
        }
        if (face.path_ != previous) {
            /*
             * Verify actual byte access through the advertised C++ path interface.
             */
            std::ifstream stream(face.path_, std::ios::binary);
            if (stream.get() == std::char_traits<char>::eof()) {
                return false;
            }
            previous = face.path_;
        }
    }
    return !Fonts::Find("") && Fonts::GetPath("XOS missing family 93852").empty();
}

}

/**
 * @brief Runs native checks and measures repeated successful path queries.
 * @return Zero on success, nonzero for inconsistent catalog results.
 * @throws std::exception If test resources cannot be acquired.
 */
int main() {
    if (!CheckReaders() || !CheckFiles()) {
        return 1;
    }

    /*
     * Desktop Apple and Windows hosts install fonts by default. Minimal Unix images may not.
     */
    const auto faces = Fonts::List();
    std::printf("%zu faces\n", faces.size());
#if defined(__APPLE__) || defined(_WIN32)
    if (faces.empty()) {
        return 2;
    }
#endif
#if defined(__APPLE__)
    /*
     * Several macOS versions publish the entire family only in Macintosh Roman records.
     */
    for (const auto* family : {"Menlo", "Helvetica", "Apple Color Emoji"}) {
        if (Fonts::GetPath(family).empty()) {
            return 4;
        }
    }
#endif
    if (!faces.empty()) {
        /*
         * Measure the public API with different names to keep the work observable.
         */
        constexpr std::size_t kQueries = 1000000;
        const auto            start    = std::chrono::steady_clock::now();
        for (std::size_t i = 0; i < kQueries; ++i) {
            if (Fonts::GetPath(faces[i % faces.size()].family_).empty()) {
                return 3;
            }
        }

        /*
         * Timing is diagnostic. Shared machines should not fail on a fixed threshold.
         */
        const auto   elapsed = std::chrono::steady_clock::now() - start;
        const double nanos   = std::chrono::duration<double, std::nano>(elapsed).count();
        std::printf("%.1f ns per warm GetPath over %zu queries\n", nanos / kQueries, kQueries);
    }
    return 0;
}
