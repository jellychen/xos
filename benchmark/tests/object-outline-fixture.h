/**
 * @file object-outline-fixture.h
 * @brief Verify per-object Sobel masks, color, widths and attachment reuse.
 */

#ifndef NXR_BENCHMARK_OBJECT_OUTLINE_FIXTURE_H
#define NXR_BENCHMARK_OBJECT_OUTLINE_FIXTURE_H

#include "../../components/nerion/isolated.h"

namespace XOS::Nerion::test {

/**
 * @brief Verify the new outline path without depending on Three.js postprocessing.
 * @param renderer Native device used to check premultiplied pixel output.
 * @return Scene with two different outline styles applied.
 */
[[nodiscard]] Image VerifyObjectOutlines(Isolated& renderer);

}  // namespace XOS::Nerion::test
#endif
