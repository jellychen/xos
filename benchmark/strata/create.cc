/**
 * @file create.cc
 * @brief Create a private volume, publish two workspace versions and reopen a rollback.
 */

#include "backend.h"

#include <components/strata/fs/dev.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <random>

namespace {

using namespace XOS::Strata;

/**
 * @brief Create an example filesystem under a private existing host directory.
 * @param file Unused host filename for this example.
 * @param options Backend and per-open settings shared by all sessions.
 * @return True when both versions and the restored live file have been verified.
 */
bool Example(const std::filesystem::path& file, const Options& options) {
    /*
     * Opening a missing container initializes the volume. All subsequent paths are internal.
     */
    Volume volume;
    if (volume.Attach(file, options) < 0 || volume.Mkdir("/docs") < 0) {
        return false;
    }
    const int fd = volume.Open("/docs/note", O_CREAT | O_EXCL | O_RDWR);
    if (fd < 0) {
        return false;
    }

    /*
     * Retain both IDs. PreadVersion never changes which version is live.
     */
    std::int64_t first = 0, second = 0;
    if (volume.Write(fd, "one", 3) != 3 || volume.Flush() < 0 ||
        volume.CreateSnapshot(first, "original") < 0 || volume.Pwrite(fd, "two", 3, 0) != 3 ||
        volume.Close(fd) < 0 || volume.CreateSnapshot(second, "revised") < 0) {
        return false;
    }
    std::array<char, 3> saved{};
    if (volume.PreadVersion("/docs/note", first, saved.data(), saved.size(), 0) != 3 ||
        std::string_view(saved.data(), saved.size()) != "one" || volume.Rollback(first) < 0 ||
        volume.Shutdown() < 0) {
        return false;
    }

    /*
     * A new owner opens the same host file. The later snapshot is still readable.
     */
    Volume                     reopened;
    std::vector<unsigned char> live;
    return reopened.Attach(file, options) == 0 && reopened.ReadFile("/docs/note", live) == 0 &&
           live == std::vector<unsigned char>{'o', 'n', 'e'} &&
           reopened.PreadVersion("/docs/note", second, saved.data(), saved.size(), 0) == 3 &&
           std::string_view(saved.data(), saved.size()) == "two" && reopened.Shutdown() == 0;
}

}

/**
 * @brief Run the example in a unique temporary directory and clean up only that directory.
 * @return Zero on success and nonzero on any unexpected result.
 */
int main() {
    auto root = std::filesystem::temp_directory_path() /
                ("strata-create-" + std::to_string(std::random_device{}()));
    if (!std::filesystem::create_directory(root)) {
        return 1;
    }
    const auto options = std::getenv("STRATA_TEST_BACKEND") ? TestOptions() : Options{};
    const bool success = Example(root / "work.strata", options);
    if (!success) {
        std::fprintf(stderr, "Volume example failed with errno %d\n", errno);
    }
    std::filesystem::remove_all(root);
    return success ? 0 : 1;
}
