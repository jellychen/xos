/**
 * @file platform-status-accuracy.h
 * @brief Declares the deterministic status accuracy fixture used by the recovery test runner.
 */

#ifndef NXR_BENCHMARK_TESTS_PLATFORM_STATUS_ACCURACY_H
#define NXR_BENCHMARK_TESTS_PLATFORM_STATUS_ACCURACY_H

#include "../../components/platform/backend/status-internal.h"

namespace XOS::Platform::Tests {

/**
 * @brief Supplies controlled readers and notifications for every status topic.
 * @return Process-lifetime adapter used only by the test runner.
 */
const Internal::StatusAdapter& StatusAccuracyAdapter();

/**
 * @brief Checks snapshots and native or sampled subscription semantics with controlled data.
 * @param backend Backend connected to the status accuracy fixture.
 */
void CheckStatusAccuracy(const Backend& backend);

}  // namespace XOS::Platform::Tests

#endif  // NXR_BENCHMARK_TESTS_PLATFORM_STATUS_ACCURACY_H
