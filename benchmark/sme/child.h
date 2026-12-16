/**
 * @file child.h
 * @brief Launch independent processes for SME verification.
 */

#ifndef XOS_SME_TEST_CHILD_H
#define XOS_SME_TEST_CHILD_H

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

/**
 * @brief Keep assertions active in release builds.
 */
#define REQUIRE(expression)                                                             \
    do {                                                                                \
        if (!(expression)) {                                                            \
            std::fprintf(stderr, "%s:%d failed %s\n", __FILE__, __LINE__, #expression); \
            std::abort();                                                               \
        }                                                                               \
    } while (false)

/**
 * @brief Start another copy of the test executable with no inherited service handles.
 * @param executable Current executable path.
 * @param mode Worker role.
 * @param name Unique service name.
 * @return Process identifier or platform handle.
 */
[[nodiscard]] std::intptr_t
Start(const char* executable, const char* mode, const std::string& name);

/**
 * @brief Verify a clean exit and release child resources.
 * @param child Identifier returned by Start.
 */
void Join(std::intptr_t child);

#endif  // XOS_SME_TEST_CHILD_H
