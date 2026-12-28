/**
 * @file descriptors.cc
 * @brief Counts open files through a process descriptor directory.
 */

#include "../../native.h"

#include <cerrno>
#include <memory>

#include <dirent.h>

namespace XOS::Me::Detail {

namespace {

/**
 * @brief Counts descriptors without including the enumeration handle.
 * @param path Borrowed stable directory name for this call.
 * @return Open descriptor count, or nullopt on a failed or incomplete scan.
 */
[[nodiscard]] std::optional<std::uint64_t> CountDescriptors(const char* path) noexcept {
    /*
     * Each enumeration owns a separate directory stream until this scope ends.
     */
    std::unique_ptr<DIR, decltype(&closedir)> directory(opendir(path), closedir);
    if (!directory) {
        return std::nullopt;
    }

    /*
     * Only numbered entries are descriptors. Stop at the end or the first read failure.
     */
    std::uint64_t count = 0;
    errno               = 0;
    while (const auto* entry = readdir(directory.get())) {
        if (entry->d_name[0] >= '0' && entry->d_name[0] <= '9') {
            ++count;
        }
    }

    /*
     * A live directory stream contributes one descriptor to its own listing.
     */
    if (errno || !count) {
        return std::nullopt;
    }
    return count - 1;
}

}  // namespace

/**
 * @brief Counts descriptors through the native live process directory.
 * @return Number of descriptors excluding the scanner, or nullopt when unavailable.
 */
[[nodiscard]] std::optional<std::uint64_t> ReadDescriptorCount() noexcept {
#if defined(__APPLE__)
    return CountDescriptors("/dev/fd");
#else
    return CountDescriptors("/proc/self/fd");
#endif
}

}  // namespace XOS::Me::Detail
