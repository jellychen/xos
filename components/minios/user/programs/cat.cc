/**
 * @file cat.cc
 * @brief Copies regular files or standard input to standard output.
 */

#include "kernel/text.h"
#include "user/include/fcntl.h"
#include "user/program-io.h"

namespace {

/**
 * @brief Streams one descriptor to stdout until EOF.
 * @param fd Readable descriptor.
 * @return True when input and output both succeed.
 */
bool Stream(int fd) noexcept {
    char bytes[512];
    for (;;) {
        const ssize_t count = read(fd, bytes, sizeof(bytes));
        if (count <= 0) {
            return count == 0;
        }
        if (!XOS::MiniOS::User::WriteAll(STDOUT_FILENO, bytes, count)) {
            return false;
        }
    }
}

}  // namespace

/**
 * @brief Concatenates the named input files.
 * @param argc Argument count.
 * @param argv Argument vector.
 * @param envp Unused environment.
 * @return Zero or a nonzero I/O status.
 */
int UserMain(int argc, char** argv, char** envp) noexcept {
    using XOS::MiniOS::Detail::MatchesText;
    using XOS::MiniOS::User::Print;

    static_cast<void>(envp);
    if (argc <= 1) {
        return Stream(STDIN_FILENO) ? 0 : 1;
    }

    bool success = true;
    for (int index = 1; index < argc; ++index) {
        const bool standard = MatchesText(argv[index], "-");
        const int  input    = standard ? STDIN_FILENO : open(argv[index], O_RDONLY);
        if (input < 0 || !Stream(input)) {
            static_cast<void>(Print(STDERR_FILENO, "cat: cannot copy "));
            static_cast<void>(Print(STDERR_FILENO, argv[index]));
            static_cast<void>(Print(STDERR_FILENO, "\n"));
            success = false;
        }
        if (input >= 0 && !standard) {
            static_cast<void>(close(input));
        }
    }
    return success ? 0 : 1;
}
