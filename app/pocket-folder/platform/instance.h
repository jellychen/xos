/**
 * @file instance.h
 * @brief Holds a POSIX kernel lock and coalesces repeated launch requests.
 */

#ifndef APP_POCKET_FOLDER_PLATFORM_INSTANCE_H
#define APP_POCKET_FOLDER_PLATFORM_INSTANCE_H

#include "runtime.h"

namespace XOS::PocketFolder::Platform {

/**
 * @brief Kernel-owned file lock released on normal shutdown and process termination.
 */
class Instance final {
public:

    /**
     * @brief Release the descriptor without unlinking an inode another process may own.
     */
    ~Instance();

    /**
     * @brief Claim the profile or post a wake request to its primary owner.
     * @param profile Absolute directory containing the instance lock.
     * @return Primary, signaled secondary, or a real filesystem failure.
     */
    [[nodiscard]] Admission Acquire(const std::filesystem::path& profile);

    /**
     * @brief Atomically consume a pending request on the UI thread.
     * @return True when the main window should be raised.
     */
    [[nodiscard]] bool Wake();

private:

    /**
     * @brief Exclusive descriptor retained until shutdown.
     */
    int file_ = -1;
};

}  // namespace XOS::PocketFolder::Platform

#endif  // APP_POCKET_FOLDER_PLATFORM_INSTANCE_H
