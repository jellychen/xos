/**
 * @file mkdir.cc
 * @brief Creates one or more directories, optionally creating missing parents.
 */

#include "kernel/text.h"
#include "user/include/errno.h"
#include "user/include/sys/stat.h"
#include "user/program-io.h"

namespace {

/**
 * @brief Accepts an existing path only if it resolves to a directory.
 * @param path Complete component prefix.
 * @return Zero or the original filesystem error.
 */
int EnsureDirectory(const char* path) noexcept {
    if (!mkdir(path, 0777)) {
        return 0;
    }
    if (errno != EEXIST) {
        return errno;
    }
    struct stat info{};
    if (stat(path, &info)) {
        return errno;
    }
    return S_ISDIR(info.st_mode) ? 0 : ENOTDIR;
}

/**
 * @brief Creates each component with the original spelling restored before return.
 * @param path Writable argv string.
 * @return Zero or the first error along the parent chain.
 */
int Parents(char* path) noexcept {
    for (char* cursor = path; *cursor; ++cursor) {
        if (*cursor != '/' || cursor == path || cursor[-1] == '/') {
            continue;
        }
        *cursor          = 0;
        const int result = EnsureDirectory(path);
        *cursor          = '/';
        if (result) {
            return result;
        }
    }
    return EnsureDirectory(path);
}

}  // namespace

/**
 * @brief Reports errors per operand, continuing with all subsequent names.
 * @return Zero when every operand succeeded.
 */
int UserMain(int argc, char** argv, char**) noexcept {
    using XOS::MiniOS::Detail::MatchesText;
    using XOS::MiniOS::User::Print;
    using XOS::MiniOS::User::ReportPathError;

    const bool parents = argc > 1 && MatchesText(argv[1], "-p");
    int        index   = parents ? 2 : 1;
    if (index < argc && MatchesText(argv[index], "--")) {
        ++index;
    }
    if (index == argc) {
        static_cast<void>(Print(STDERR_FILENO, "usage: mkdir [-p] DIRECTORY...\n"));
        return 2;
    }
    int result = 0;
    for (; index < argc; ++index) {
        const int error = parents ? Parents(argv[index]) : mkdir(argv[index], 0777) ? errno : 0;
        if (error) {
            ReportPathError("mkdir", argv[index], error);
            result = 1;
        }
    }
    return result;
}
