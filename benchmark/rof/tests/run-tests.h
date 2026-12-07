/**
 * @file run-tests.h
 * @brief Shared entry point for ROF console and application regression hosts.
 */

#ifndef XOS_BENCHMARK_ROF_RUN_TESTS_H
#define XOS_BENCHMARK_ROF_RUN_TESTS_H

namespace XOS::Rof::Tests {

/**
 * @brief Run the complete ROF regression suite in a temporary directory.
 * @return Zero on success or one after reporting a failure.
 */
int RunRofTests();

}  // namespace XOS::Rof::Tests

#endif  // XOS_BENCHMARK_ROF_RUN_TESTS_H
