/**
 * @file directory.cc
 * @brief Reads and changes a POSIX working directory using native path bytes.
 */

#include "../../me.h"

#include <cerrno>

#include <unistd.h>

namespace XOS::Me {

/**
 * @brief Reads the live working directory. Coordinate concurrent changes externally.
 * @return Owned directory path, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> GetWorkingDirectory() {
    /*
     * Grow only on ERANGE. Deleted or inaccessible directories cannot be recovered by retrying.
     */
    std::string path(256, '\0');
    while (!getcwd(path.data(), path.size())) {
        if (errno != ERANGE || path.size() > path.max_size() / 2) {
            return std::nullopt;
        }
        path.resize(path.size() * 2);
    }
    path.resize(std::char_traits<char>::length(path.data()));
    return path;
}

/**
 * @brief Changes the working directory shared by all threads.
 * @param path Borrowed nonempty directory path without embedded NUL.
 * @return True on success, false on rejection or lack of platform support.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] bool SetWorkingDirectory(std::string_view path) {
    /*
     * The caller's view may lack a terminator or contain a misleading suffix.
     */
    return !path.empty() && path.find('\0') == path.npos && chdir(std::string(path).c_str()) == 0;
}

}  // namespace XOS::Me
