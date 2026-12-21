/**
 * @file cp.cc
 * @brief Copies regular files without truncating a source alias.
 */

#include "kernel/text.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/string.h"
#include "user/include/sys/stat.h"
#include "user/program-io.h"

namespace {

/**
 * @brief Copies the byte stream after both open descriptors pass identity checks.
 * @param source Readable regular file.
 * @param dir Directory or AT_FDCWD.
 * @param name Relative basename or full destination operand.
 * @return Zero or the first error encountered.
 */
int Copy(int source, int dir, const char* name) noexcept {
    struct stat from{}, to{};
    if (fstat(source, &from)) {
        return errno;
    }
    if (!S_ISREG(from.st_mode)) {
        return EISDIR;
    }
    const int target = openat(dir, name, O_WRONLY | O_CREAT, from.st_mode & 0777u);
    if (target < 0) {
        return errno;
    }
    int error = 0;
    if (fstat(target, &to)) {
        error = errno;
    } else if ((from.st_dev == to.st_dev && from.st_ino == to.st_ino) || !S_ISREG(to.st_mode)) {
        error = EINVAL;
    } else if (ftruncate(target, 0)) {
        error = errno;
    }
    char data[1024];
    while (!error) {
        const auto count = read(source, data, sizeof(data));
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (!count) {
            break;
        }
        if (count < 0 || !XOS::MiniOS::User::WriteAll(target, data, count)) {
            error = errno;
        }
    }
    return close(target) && !error ? errno : error;
}

}  // namespace

/**
 * @brief Copies one or more sources to a file or directory, continuing after errors.
 */
int UserMain(int argc, char** argv, char**) noexcept {
    using namespace XOS::MiniOS::User;
    const int first = argc > 1 && XOS::MiniOS::Detail::MatchesText(argv[1], "--") ? 2 : 1;
    if (argc - first < 2) {
        static_cast<void>(Print(2, "usage: cp SOURCE... TARGET\n"));
        return 2;
    }
    const char* target = argv[argc - 1];
    const int   dir    = open(target, O_RDONLY | O_DIRECTORY);
    if (dir < 0 && argc - first > 2) {
        ReportPathError("cp", target, errno);
        return 1;
    }
    int status = 0;
    for (int i = first; i < argc - 1; ++i) {
        const char* path   = argv[i];
        const auto* slash  = strrchr(path, '/');
        const char* name   = dir < 0 ? target : slash ? slash + 1 : path;
        const int   source = open(path, O_RDONLY);
        const int   error  = source < 0 ? errno : Copy(source, dir < 0 ? AT_FDCWD : dir, name);
        if (source >= 0) {
            close(source);
        }
        if (error) {
            ReportPathError("cp", source < 0 ? path : target, error);
            status = 1;
        }
    }
    if (dir >= 0) {
        close(dir);
    }
    return status;
}
