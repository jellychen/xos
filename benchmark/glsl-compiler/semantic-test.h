/**
 * @file semantic-test.h
 * @brief Declares shader execution fixtures and pipeline checks.
 */

#ifndef XOS_BENCHMARK_GLSL_COMPILER_SEMANTIC_TEST_H
#define XOS_BENCHMARK_GLSL_COMPILER_SEMANTIC_TEST_H

namespace XOS::Glsl::Test {

/**
 * @brief Checks both optimization modes and exports inputs and expected results for device tests.
 * @return True when all frontend, AST and code generation checks pass.
 */
bool CheckSemantics();

}

#endif
