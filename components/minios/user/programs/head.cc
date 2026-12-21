/**
 * @file head.cc
 * @brief Prints the first requested lines and restores seekable input offsets.
 */

#include "kernel/text.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/stdlib.h"
#include "user/program-io.h"

namespace {

/**
 * @brief Stops at the last requested newline, restoring surplus data on seekable files.
 */
bool Prefix(int fd, unsigned long lines) noexcept {
    char data[512];
    while (lines) {
        const auto count = read(fd, data, sizeof(data));
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return count == 0;
        }
        ssize_t used = 0;
        while (used < count && lines) {
            lines -= data[used++] == '\n';
        }
        if (used < count) {
            lseek(fd, used - count, SEEK_CUR);
        }
        if (!XOS::MiniOS::User::WriteAll(1, data, used)) {
            return false;
        }
    }
    return true;
}

}  // namespace

/**
 * @brief Handles -n, multiple files, explicit stdin and header spacing.
 */
int UserMain(int argc, char** argv, char**) noexcept {
    using XOS::MiniOS::Detail::MatchesText;
    using namespace XOS::MiniOS::User;
    int           first = 1;
    unsigned long lines = 10;
    if (argc > 1 && argv[1][0] == '-' && argv[1][1] == 'n') {
        const char* number = argv[first++] + 2;
        if (!*number && first < argc) {
            number = argv[first++];
        }
        char* end = nullptr;
        errno     = 0;
        lines     = strtoul(number, &end, 10);
        if (*number < '0' || *number > '9' || errno || *end) {
            static_cast<void>(Print(2, "usage: head [-n NUMBER] [FILE...]\n"));
            return 2;
        }
    }
    if (first < argc && MatchesText(argv[first], "--")) {
        ++first;
    }
    int index  = first;
    int status = 0;
    do {
        const auto* name  = index == argc ? "-" : argv[index];
        const bool  input = MatchesText(name, "-");
        const int   fd    = input ? 0 : open(name, O_RDONLY);
        if (fd >= 0 && argc - first > 1 &&
            (!Print(1, index == first ? "==> " : "\n==> ") || !Print(1, name) ||
             !Print(1, " <==\n"))) {
            return 1;
        }
        if (fd < 0 || !Prefix(fd, lines)) {
            ReportPathError("head", name, errno);
            status = 1;
        }
        if (fd >= 0 && !input) {
            close(fd);
        }
    } while (++index < argc);
    return status;
}
