/**
 * @file mkdir.cc
 * @brief Creates the named directories through the POSIX runtime.
 */

#include "user/include/errno.h"
#include "user/include/sys/stat.h"
#include "user/program-io.h"

/**
 * @brief Creates each operand independently and reports any failed path.
 * @param argc Argument count.
 * @param argv Argument strings.
 * @param envp Inherited environment.
 * @return Zero when every directory was created.
 */
int UserMain(int argc, char** argv, char** envp) noexcept {
    using XOS::MiniOS::User::Print;
    using XOS::MiniOS::User::ReportPathError;
    static_cast<void>(envp);

    if (argc < 2) {
        static_cast<void>(Print(STDERR_FILENO, "usage: mkdir DIRECTORY...\n"));
        return 2;
    }
    int result = 0;
    for (int index = 1; index < argc; ++index) {
        if (mkdir(argv[index], 0755) != 0) {
            ReportPathError("mkdir", argv[index], errno);
            result = 1;
        }
    }
    return result;
}
