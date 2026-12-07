/**
 * @file value-stress.h
 * @brief Declares the deterministic Val release stress tests.
 */

#ifndef BENCHMARK_VAL_VALUE_STRESS_H
#define BENCHMARK_VAL_VALUE_STRESS_H

namespace XOS::Val::Test {

/**
 * @brief Check container ownership and numeric conversions against deterministic inputs.
 */
void RunValueStress();

}  // namespace XOS::Val::Test

#endif  // BENCHMARK_VAL_VALUE_STRESS_H
