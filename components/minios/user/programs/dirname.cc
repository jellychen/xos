/**
 * @file dirname.cc
 * @brief Prints the directory prefix without requiring the path to exist.
 */

#include "user/include/libgen.h"
#include "user/include/string.h"
#include "user/program-io.h"

/**
 * @brief Accepts an optional option delimiter followed by one path.
 * @param argc Number of arguments including the program name.
 * @param argv Mutable argument vector supplied by the executable loader.
 * @param envp Unused inherited environment.
 * @return Zero on success, one on output failure or two for invalid operands.
 */
int UserMain(int argc, char** argv, [[maybe_unused]] char** envp) noexcept {
    using XOS::MiniOS::User::Print;

    /*
     * The delimiter permits names beginning with a hyphen.
     */
    const int first = argc > 1 && !strcmp(argv[1], "--") ? 2 : 1;
    if (argc != first + 1) {
        static_cast<void>(Print(STDERR_FILENO, "usage: dirname string\n"));
        return 2;
    }
    return Print(STDOUT_FILENO, dirname(argv[first])) && Print(STDOUT_FILENO, "\n") ? 0 : 1;
}
