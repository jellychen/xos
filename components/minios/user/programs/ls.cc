/**
 * @file ls.cc
 * @brief Enumerates visible names in a filesystem directory.
 */

#include "user/include/dirent.h"
#include "user/include/errno.h"
#include "user/program-io.h"

/**
 * @brief Lists one directory, defaulting to the working directory.
 * @param argc Argument count.
 * @param argv Argument vector.
 * @param envp Unused environment.
 * @return Zero or a nonzero error status.
 */
int UserMain(int argc, char** argv, char** envp) noexcept {
    using XOS::MiniOS::User::Print;

    static_cast<void>(envp);
    if (argc > 2) {
        static_cast<void>(Print(STDERR_FILENO, "usage: ls [DIRECTORY]\n"));
        return 2;
    }
    DIR* directory = opendir(argc == 2 ? argv[1] : ".");
    if (directory == nullptr) {
        static_cast<void>(Print(STDERR_FILENO, "ls: cannot open directory\n"));
        return 1;
    }
    bool ok = true;
    for (;;) {
        errno               = 0;
        const dirent* entry = readdir(directory);
        if (entry == nullptr) {
            ok = errno == 0;
            break;
        }
        if (entry->d_name[0] != '.' &&
            (!Print(STDOUT_FILENO, entry->d_name) || !Print(STDOUT_FILENO, "\n"))) {
            ok = false;
            break;
        }
    }
    return closedir(directory) == 0 && ok ? 0 : 1;
}
