/**
 * @file echo.cc
 * @brief Prints argument words with a separating space.
 */

#include "kernel/text.h"
#include "user/program-io.h"

/**
 * @brief Writes the requested text.
 * @param argc Argument count.
 * @param argv Argument vector.
 * @param envp Unused environment.
 * @return Zero or a nonzero I/O status.
 */
int UserMain(int argc, char** argv, char** envp) noexcept {
    using XOS::MiniOS::Detail::MatchesText;
    using XOS::MiniOS::User::Print;

    static_cast<void>(envp);
    const bool newline = argc < 2 || !MatchesText(argv[1], "-n");
    const int  first   = newline ? 1 : 2;
    for (int index = first; index < argc; ++index) {
        if ((index != first && !Print(STDOUT_FILENO, " ")) || !Print(STDOUT_FILENO, argv[index])) {
            return 1;
        }
    }
    return newline && !Print(STDOUT_FILENO, "\n") ? 1 : 0;
}
