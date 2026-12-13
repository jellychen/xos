/**
 * @file ld-mini.cc
 * @brief Interpreter for native AArch64 position-independent executables.
 */

#include "user/include/unistd.h"

extern "C" int MiniOSRunPie(const char* path, int argc, char** argv, char** envp) noexcept;

/**
 * @brief The kernel passes the immutable image path separately from caller-controlled argv.
 */
extern "C" [[noreturn]] void
_start(int argc, char** argv, char** envp, unsigned, const char* path) noexcept {
    _exit(path ? MiniOSRunPie(path, argc, argv, envp) : 126);
}
