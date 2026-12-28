/**
 * @file basename.cc
 * @brief Prints a path's final component with an optional literal suffix removed.
 */

#include "user/include/libgen.h"
#include "user/include/string.h"
#include "user/program-io.h"

/**
 * @brief Accepts an optional option delimiter, a path and at most one suffix.
 * @param argc Number of arguments including the program name.
 * @param argv Mutable argument vector supplied by the executable loader.
 * @param envp Unused inherited environment.
 * @return Zero on success, one on output failure or two for invalid operands.
 */
int UserMain(int argc, char** argv, [[maybe_unused]] char** envp) noexcept {
    using namespace XOS::MiniOS::User;

    /*
     * The suffix is an operand even when it begins with a hyphen.
     */
    const int first = argc > 1 && !strcmp(argv[1], "--") ? 2 : 1;
    if (argc <= first || argc > first + 2) {
        static_cast<void>(Print(STDERR_FILENO, "usage: basename string [suffix]\n"));
        return 2;
    }

    /*
     * A suffix identical to the entire name leaves the name intact.
     */
    const char* name   = basename(argv[first]);
    size_t      length = strlen(name);
    if (argc == first + 2) {
        const char*  suffix = argv[first + 1];
        const size_t remove = strlen(suffix);
        if (remove < length && !memcmp(name + length - remove, suffix, remove)) {
            length -= remove;
        }
    }
    return WriteAll(STDOUT_FILENO, name, length) && Print(STDOUT_FILENO, "\n") ? 0 : 1;
}
