/**
 * @file env.cc
 * @brief Displays the inherited process environment.
 */

#include "user/program-io.h"

/**
 * @brief Prints each inherited entry on its own line.
 * @param argc Argument count.
 * @param argv Unused arguments.
 * @param envp Null-terminated environment.
 * @return Zero or a nonzero error status.
 */
int UserMain(int argc, char** argv, char** envp) noexcept {
    using XOS::MiniOS::User::Print;

    static_cast<void>(argv);
    if (argc > 1) {
        static_cast<void>(Print(STDERR_FILENO, "usage: env\n"));
        return 2;
    }
    for (char** entry = envp; entry != nullptr && *entry != nullptr; ++entry) {
        if (!Print(STDOUT_FILENO, *entry) || !Print(STDOUT_FILENO, "\n")) {
            return 1;
        }
    }
    return 0;
}
