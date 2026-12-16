/**
 * @file reopen.cc
 * @brief Measure verified positioned reads after closing and reopening the backing volume.
 */

#include "../../components/strata/fs/volume.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>

#include <fcntl.h>
#include <unistd.h>

namespace {

using namespace XOS::Strata;

/**
 * @brief Stop on an I/O failure or a stale cached value.
 * @param valid Success condition.
 */
void Verify(bool valid) {
    if (!valid) {
        std::abort();
    }
}

/**
 * @brief Compare one read per page and repeated reads of a one MiB working set.
 * @param file Temporary file or Strata container on the measured host disk.
 * @param data Deterministic file contents, eight MiB.
 * @param budget Cache bytes for Strata, negative for the native comparison.
 * @return Initial and repeated verified 4 KiB reads per second.
 */
std::array<double, 2> Run(
    const std::filesystem::path&      file,
    const std::vector<unsigned char>& data,
    std::int64_t                      budget) {
    bool native = budget < 0;
    if (native) {
        auto fd = open(file.c_str(), O_CREAT | O_EXCL | O_RDWR, 0600);
        Verify(fd >= 0 && write(fd, data.data(), data.size()) == static_cast<ssize_t>(data.size()));
        Verify(fsync(fd) == 0 && close(fd) == 0);
    } else {
        Options options;
        options.cache_bytes_ = budget;
        Volume initial;
        Verify(initial.Attach(file, options) == 0);
        auto fd = initial.Open("/data", O_CREAT | O_RDWR);
        Verify(
            fd >= 0 &&
            initial.Write(fd, data.data(), data.size()) == static_cast<ssize_t>(data.size()));
        Verify(initial.Close(fd) == 0);
    }

    /*
     * Both files are reopened without dropping the system page cache. Each initial request
     * targets a different 64 KiB page. Repeated reads touch sixteen non-adjacent pages.
     */
    Volume volume;
    Verify(native || volume.Attach(file) == 0);
    auto fd = native ? open(file.c_str(), O_RDONLY) : volume.Open("/data", O_RDONLY);
    Verify(fd >= 0);
    std::array<unsigned char, 4096> buffer{};
    auto                            run = [&](unsigned count, bool repeat) {
        auto begin = std::chrono::steady_clock::now();
        for (unsigned i = 0; i < count; ++i) {
            auto page   = repeat ? ((i * 11) % 16) * 8 : (i * 37) % 128;
            auto offset = page * 65536 + ((i / 16) % 16) * buffer.size();
            auto size   = native ? pread(fd, buffer.data(), buffer.size(), offset)
                                 : volume.Pread(fd, buffer.data(), buffer.size(), offset);
            Verify(
                size == 4096 && buffer.front() == data[offset] &&
                buffer.back() == data[offset + buffer.size() - 1]);
        }

        return count /
               std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    };

    auto first = run(128, false);
    auto hot   = run(16384, true);
    Verify((native ? close(fd) : volume.Close(fd)) == 0);

    return {first, hot};
}

}

/**
 * @brief Report the median of three reopen runs for the native and two Strata cache profiles.
 * @return Zero after every verified read succeeds.
 */
int main() {
    auto dir = std::filesystem::temp_directory_path() /
               ("strata-reopen-" + std::to_string(std::random_device{}()));
    Verify(std::filesystem::create_directory(dir));
    std::vector<unsigned char> data(8 << 20);
    std::mt19937               random(821);
    for (auto& byte : data) {
        byte = static_cast<unsigned char>(random());
    }

    for (auto budget : {-1, 0, 1 << 20}) {
        std::array<double, 3> initial{};
        std::array<double, 3> repeated{};
        for (unsigned i = 0; i < initial.size(); ++i) {
            auto file   = dir / (std::to_string(budget) + "-" + std::to_string(i));
            auto rates  = Run(file, data, budget);
            initial[i]  = rates[0];
            repeated[i] = rates[1];
        }

        std::sort(initial.begin(), initial.end());
        std::sort(repeated.begin(), repeated.end());
        std::printf(
            "%s first %.0f/s repeated %.0f/s\n",
            budget < 0 ? "native"
            : budget   ? "1 MiB"
                       : "uncached",
            initial[1],
            repeated[1]);
    }

    std::filesystem::remove_all(dir);
}
