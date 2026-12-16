/**
 * @file dev-cxx.cc
 * @brief Checked single-transaction helpers for C++ workspace users.
 */

#include "dev-cxx.h"

namespace XOS::Strata::Dev {

/**
 * @brief Replace an entire live file without exposing an intermediate empty file.
 * @param path Absolute regular file path.
 * @param bytes Borrowed input, empty to clear the file.
 * @return SUCCESS on commit or the first storage error.
 */
Status Workspace::WriteFile(const std::string& path, std::span<const unsigned char> bytes) {
    /*
     * Batch restores the handle table and prior contents on failure. Do not close
     * a failed writer outside that transaction or accidentally publish a prefix.
     */
    return Result(volume_.Batch([&](Volume& volume) {
        const int fd = volume.Open(path, O_CREAT | O_WRONLY | O_TRUNC);
        if (fd < 0) {
            return -1;
        }
        if (!bytes.empty()) {
            const auto written = volume.Write(fd, bytes.data(), bytes.size());
            if (written < 0 || static_cast<std::size_t>(written) != bytes.size()) {
                return -1;
            }
        }
        return volume.Close(fd);
    }));
}

}
