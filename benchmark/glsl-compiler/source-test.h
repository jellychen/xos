/**
 * @file source-test.h
 * @brief Shares AST-only source regression checks across frontend fixtures.
 */

#ifndef XOS_BENCHMARK_GLSL_COMPILER_SOURCE_TEST_H
#define XOS_BENCHMARK_GLSL_COMPILER_SOURCE_TEST_H

#include "../../components/glsl/compiler/program/program.h"

namespace XOS::Glsl::Test {

/**
 * @brief Checks target-specific generated text and optionally exports it for external compilation.
 * @param program Typed fixture stripped of source bytes.
 * @param index Stable fixture number.
 * @return True when all applicable output versions succeed.
 */
bool CheckSource(const GLSL::Program& program, std::size_t index);

}

#endif
