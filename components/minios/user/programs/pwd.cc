/**
 * @file pwd.cc
 * @brief Prints the physical pathname of the working directory.
 */

#include "user/include/errno.h"
#include "user/program-io.h"

/**
 * @brief Prints one absolute directory path to standard output.
 * @param argc Argument count.
 * @param argv Argument strings.
 * @param envp Inherited environment.
 * @return Zero on success or a utility exit status.
 */
int UserMain(int argc, char** argv, char** envp) noexcept {
    using XOS::MiniOS::User::Print;
    using XOS::MiniOS::User::ReportPathError;
    static_cast<void>(argv);
    static_cast<void>(envp);

    if (argc != 1) {
        static_cast<void>(Print(STDERR_FILENO, "usage: pwd\n"));
        return 2;
    }
    char directory[512];
    if (getcwd(directory, sizeof(directory)) == nullptr) {
        ReportPathError("pwd", ".", errno);
        return 1;
    }

    return Print(STDOUT_FILENO, directory) && Print(STDOUT_FILENO, "\n") ? 0 : 1;
}
