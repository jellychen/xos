/**
 * @file child.cc
 * @brief Execute workers using the desktop process API.
 */

#include "child.h"

#ifdef _WIN32
#include <process.h>
#else
#include <cerrno>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

/**
 * @brief Start another copy of the test executable with no inherited service handles.
 * @param executable Current executable path.
 * @param mode Worker role.
 * @param name Unique service name.
 * @return Process identifier or platform handle.
 */
std::intptr_t Start(const char* executable, const char* mode, const std::string& name) {
#ifdef _WIN32
    const auto child = _spawnl(_P_NOWAIT, executable, "sme", mode, name.c_str(), nullptr);
    REQUIRE(child != -1);
#else
    pid_t child{};
    char* args[] = {
        const_cast<char*>(executable),
        const_cast<char*>(mode),
        const_cast<char*>(name.c_str()),
        nullptr};
    REQUIRE(posix_spawnp(&child, executable, nullptr, nullptr, args, environ) == 0);
#endif
    return child;
}

/**
 * @brief Verify a clean exit and release child resources.
 * @param child Identifier returned by Start.
 */
void Join(std::intptr_t child) {
    int status = 0;
#ifdef _WIN32
    REQUIRE(_cwait(&status, child, 0) == child && status == 0);
#else
    pid_t result;
    do {
        result = waitpid(static_cast<pid_t>(child), &status, 0);
    } while (result < 0 && errno == EINTR);
    REQUIRE(result == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
#endif
}
