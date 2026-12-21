/**
 * @file crt.cc
 * @brief User entry shim for independently linked executables.
 */

#include "user/include/unistd.h"

#if MINIOS_MODULE_stdio
/*
 * A weak reference leaves executables without stream I/O independent of stdio.
 */
extern "C" int fflush(struct MiniOSFile*) noexcept __attribute__((weak));
#endif

/**
 * @brief Application entry resolved when the individual static ELF is linked.
 * @param argc Argument count.
 * @param argv Null-terminated argument vector.
 * @param envp Null-terminated environment vector.
 * @return Process exit status.
 */
int UserMain(int argc, char** argv, char** envp) noexcept;

/**
 * @brief Calls the application entry and returns its exit status to MiniOS.
 * @param argc Argument count.
 * @param argv Null-terminated argument vector.
 * @param envp Null-terminated environment vector.
 */
extern "C" [[noreturn]] void _start(int argc, char** argv, char** envp) noexcept {
    environ          = envp;
    const int status = UserMain(argc, argv, envp);
#if MINIOS_MODULE_stdio
    if (fflush) {
        fflush(nullptr);
    }
#endif
    _exit(status);
}
