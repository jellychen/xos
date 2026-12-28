/**
 * @file libgen.cc
 * @brief Allocation-free final-component and directory extraction for mutable paths.
 */

#include "user/include/libgen.h"

#include "user/include/string.h"

namespace {

/**
 * @brief Splits a nonempty path after excluding its trailing slash run.
 * @param path First byte of a nonempty, writable pathname.
 * @param directory Select the parent prefix instead of the last component.
 * @return Borrowed substring or constant for a synthetic result.
 */
[[nodiscard]] char* Component(char* path, bool directory) noexcept {
    /*
     * End always points past the final non-slash. A path of only slashes,
     * including exactly two, names the single root on every target.
     */
    char* end = path + strlen(path);
    while (end != path && end[-1] == '/') {
        --end;
    }
    if (end == path) {
        if (directory && path[1]) {
            path[1] = '\0';
        }
        return directory ? path : const_cast<char*>("/");
    }

    /*
     * Preserve all interior bytes, including unresolvable ".." components.
     */
    char* start = end;
    while (start != path && start[-1] != '/') {
        --start;
    }
    if (!directory) {
        if (*end) {
            *end = '\0';
        }
        return start;
    }
    if (start == path) {
        return const_cast<char*>(".");
    }

    /*
     * Keep the first leading slash for an absolute, one-component path.
     */
    while (start != path && start[-1] == '/') {
        --start;
    }
    if (start == path) {
        start = path + 1;
    }
    *start = '\0';
    return path;
}

}  // namespace

/**
 * @brief Selects the final name, treating missing and empty input as the current directory.
 * @param path Mutable pathname, possibly null.
 * @return Borrowed component or constant dot or root.
 */
extern "C" char* basename(char* path) noexcept {
    return path && *path ? Component(path, false) : const_cast<char*>(".");
}

/**
 * @brief Selects the lexical parent, retaining interior slash runs.
 * @param path Mutable pathname, possibly null.
 * @return Borrowed parent or constant dot or root.
 */
extern "C" char* dirname(char* path) noexcept {
    return path && *path ? Component(path, true) : const_cast<char*>(".");
}
