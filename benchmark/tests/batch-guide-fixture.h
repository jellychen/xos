/**
 * @file batch-guide-fixture.h
 * @brief Cross-device regression capture for batch edits and imported GTAO surfaces.
 */

#ifndef NXR_BENCHMARK_BATCH_GUIDE_FIXTURE_H
#define NXR_BENCHMARK_BATCH_GUIDE_FIXTURE_H

#include "../../components/nerion/core/image.h"

namespace XOS::Nerion {

class Isolated;

namespace test {

/**
 * @brief Render a lossless atlas with stable-ID geometry and depth/normal diagnostics.
 */
[[nodiscard]] Image CaptureBatchGuide(Isolated& renderer);

}  // namespace test
}  // namespace XOS::Nerion
#endif
