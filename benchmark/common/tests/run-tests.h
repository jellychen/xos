/**
 * @file run-tests.h
 * @brief Shares the Common regression suite between command-line and application launchers.
 */

#ifndef COMMON_TESTS_RUN_TESTS_H
#define COMMON_TESTS_RUN_TESTS_H

#include <filesystem>

namespace XOS::Common::Tests {

/**
 * @brief Resolve the harness path without narrowing the executable name on Windows.
 * @param argvZero Program name supplied by the host.
 * @return Native path of the executable to launch again.
 */
std::filesystem::path ExecutablePath(const char* argvZero);

/**
 * @brief Run all regression groups once in the current process.
 * @param executable Writable, null-terminated path for tests that launch this executable.
 */
void RunCommonTests(char* executable);

}  // namespace XOS::Common::Tests

#endif  // COMMON_TESTS_RUN_TESTS_H
