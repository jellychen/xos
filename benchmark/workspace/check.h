/**
 * @file check.h
 * @brief Checks workspace test expectations without disabling cleanup in release builds.
 */

#ifndef BENCHMARK_WORKSPACE_CHECK_H
#define BENCHMARK_WORKSPACE_CHECK_H

#include <stdexcept>
#include <string>

/**
 * @brief Check a condition in every build mode while preserving stack cleanup on failure.
 * @param condition Expression evaluated once.
 * @throws std::runtime_error If the condition is false.
 */
#define WORKSPACE_CHECK(condition)                                                 \
    do {                                                                           \
        if (!(condition)) {                                                        \
            throw std::runtime_error(                                              \
                std::string(#condition) + " at line " + std::to_string(__LINE__)); \
        }                                                                          \
    } while (false)

#endif
