/**
 * @file process.cc
 * @brief Uses the standard filesystem and processor clock on unrecognized hosts.
 */

#include "../../me.h"

#include <ctime>
#include <filesystem>

namespace XOS::Me {

/**
 * @brief Reads the live working directory. Coordinate concurrent changes externally.
 * @return Owned directory path, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> GetWorkingDirectory() {
    /*
     * Use the error-code overload for an inaccessible or removed directory.
     */
    std::error_code error;
    const auto      path = std::filesystem::current_path(error);
    if (error) {
        return std::nullopt;
    }
    return path.string();
}

/**
 * @brief Changes the working directory shared by all threads.
 * @param path Borrowed nonempty directory path without embedded NUL.
 * @return True on success, false on rejection or lack of platform support.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] bool SetWorkingDirectory(std::string_view path) {
    /*
     * Only terminated complete paths may reach the host filesystem.
     */
    if (path.empty() || path.find('\0') != path.npos) {
        return false;
    }
    std::error_code error;
    std::filesystem::current_path(path, error);
    return !error;
}

/**
 * @brief Reads total user and kernel CPU time consumed by this process.
 * @return Cumulative CPU duration, or nullopt if unavailable.
 */
[[nodiscard]] std::optional<std::chrono::nanoseconds> GetCpuTime() noexcept {
    /*
     * The standard processor clock may be unavailable or have wrapped.
     */
    const auto ticks = std::clock();
    if (ticks == static_cast<std::clock_t>(-1) || ticks < 0) {
        return std::nullopt;
    }
    const auto seconds = std::chrono::duration<double>(static_cast<double>(ticks) / CLOCKS_PER_SEC);
    return std::chrono::duration_cast<std::chrono::nanoseconds>(seconds);
}

/**
 * @brief Copies the argument vector exposed by the runtime.
 * @return Owned arguments preserving empty strings, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<Arguments> GetArguments() {
    /*
     * Standard C++ does not retain main's argument vector for library calls.
     */
    return std::nullopt;
}

}  // namespace XOS::Me
