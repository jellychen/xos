/**
 * @file directory-scan.h
 * @brief Provides an owning cross-platform directory scan.
 */

#ifndef NXR_OS_DIRECTORY_SCAN_H
#define NXR_OS_DIRECTORY_SCAN_H

#include "result.h"

#include "common/path/path.h"

#include <filesystem>
#include <memory>
#include <optional>

namespace XOS::OS {

/**
 * @brief Reads directory entries lazily and releases the native cursor when destroyed.
 * @details Use one thread per scan. Concurrent modification of the directory has native semantics.
 */
class DirectoryScan final {
public:

    /**
     * @brief Transfer ownership of the scan, leaving the original at end of scan.
     * @param other Owner to move from.
     */
    DirectoryScan(DirectoryScan&& other) noexcept;

    /**
     * @brief Release any current scan and adopt another.
     * @param other Owner to move from.
     * @return This scan.
     */
    DirectoryScan& operator=(DirectoryScan&& other) noexcept;

    /**
     * @brief Close the native directory cursor.
     */
    ~DirectoryScan();

    /**
     * @brief Read the next entry, skipping the dot and dot-dot entries.
     * @return Owned entry path, an empty optional at end of scan, or a native error.
     */
    [[nodiscard]] Result<std::optional<std::filesystem::path>> Next();

private:

    friend Result<DirectoryScan> ScanDir(XOS::Common::Path::PathView);

    struct State;

    /**
     * @brief Adopt an open native cursor.
     * @param state Cursor and native scan state.
     */
    explicit DirectoryScan(std::unique_ptr<State> state) noexcept;

    /**
     * @brief Native directory and iteration state, null for a completed or moved-from scan.
     */
    std::unique_ptr<State> state_;
};

}  // namespace XOS::OS

#endif  // NXR_OS_DIRECTORY_SCAN_H
