/**
 * @file mounted.h
 * @brief Exercises the desktop mount lifecycle on an isolated local volume.
 */

#ifndef BENCHMARK_POCKET_FOLDER_MOUNTED_H
#define BENCHMARK_POCKET_FOLDER_MOUNTED_H

#include <filesystem>

namespace XOS::PocketFolder {

/**
 * @brief Run a workspace and a whole-disk mount round trip on a new directory.
 * @param folder Exclusive new temporary directory.
 * @return True if the host and reopened workspace agree.
 */
[[nodiscard]] bool MountedRoundTrip(const std::filesystem::path& folder);

}  // namespace XOS::PocketFolder

#endif  // BENCHMARK_POCKET_FOLDER_MOUNTED_H
