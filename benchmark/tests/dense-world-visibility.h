/**
 * @file dense-world-visibility.h
 * @brief Verify exact, occluded and visible paths through a dense offscreen blocker.
 */

#ifndef NXR_BENCHMARK_DENSE_WORLD_VISIBILITY_H
#define NXR_BENCHMARK_DENSE_WORLD_VISIBILITY_H

#include "../../components/nerion/isolated.h"

namespace XOS::Nerion::test {

/**
 * @brief Verify an offscreen gate and its aperture in the same pose at two tessellation levels.
 * @param options Native backend and driver configuration.
 * @param benchmark Also measure complete frames after warming each visibility representation.
 * @return Linear capture strip with an open gate, holes, and opaque reference.
 */
[[nodiscard]] Image CaptureDenseWorldVisibility(const IsolatedOptions& options, bool benchmark);

}  // namespace XOS::Nerion::test
#endif
