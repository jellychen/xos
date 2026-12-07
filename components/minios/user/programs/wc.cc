/**
 * @file wc.cc
 * @brief Counts bytes in a file or on standard input.
 */

#include "kernel/text.h"
#include "user/include/fcntl.h"
#include "user/program-io.h"

/**
 * @brief Implements the byte-counting form of wc.
 * @param argc Argument count.
 * @param argv Argument vector.
 * @param envp Unused environment.
 * @return Zero on success, or a nonzero error status.
 */
int UserMain(int argc, char** argv, char** envp) noexcept {
    using XOS::MiniOS::Detail::MatchesText;
    using XOS::MiniOS::User::Print;
    using XOS::MiniOS::User::PrintCount;

    static_cast<void>(envp);
    if (argc < 2 || argc > 3 || !MatchesText(argv[1], "-c")) {
        static_cast<void>(Print(STDERR_FILENO, "usage: wc -c [FILE]\n"));
        return 2;
    }

    const bool standard = argc == 2 || MatchesText(argv[2], "-");
    const int  input    = standard ? STDIN_FILENO : open(argv[2], O_RDONLY);
    if (input < 0) {
        static_cast<void>(Print(STDERR_FILENO, "wc: cannot open input\n"));
        return 1;
    }
    uint64_t bytes = 0;
    char     buffer[512];
    ssize_t  count;
    while ((count = read(input, buffer, sizeof(buffer))) > 0) {
        bytes += count;
    }
    if (!standard) {
        static_cast<void>(close(input));
    }
    return count < 0 || !PrintCount(STDOUT_FILENO, bytes) || !Print(STDOUT_FILENO, "\n") ? 1 : 0;
}
