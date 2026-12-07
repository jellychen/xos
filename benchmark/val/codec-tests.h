/**
 * @file codec-tests.h
 * @brief Declares native Val binary codec verification.
 */

#ifndef BENCHMARK_VAL_CODEC_TESTS_H
#define BENCHMARK_VAL_CODEC_TESTS_H

namespace XOS::Val::Test {

/**
 * @brief Check wire compatibility, malformed input and ownership transfers.
 */
void RunCodecTests();

}  // namespace XOS::Val::Test

#endif  // BENCHMARK_VAL_CODEC_TESTS_H
