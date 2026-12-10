/**
 * @file official-afterimage.h
 * @brief Compare the original rotating box and its temporal Afterimage history.
 */

#ifndef NXR_BENCHMARK_OFFICIAL_AFTERIMAGE_H
#define NXR_BENCHMARK_OFFICIAL_AFTERIMAGE_H

#include "../../components/nerion/isolated.h"

namespace XOS::Nerion::test {

/**
 * @brief Capture all reference ticks after replaying the original temporal sequence.
 * @param renderer Native device used for rendering and readback.
 * @return Top-down comparison sheet of the requested frames.
 */
[[nodiscard]] Image CaptureOfficialAfterimage(Isolated& renderer);

/**
 * @brief Time the rotating box and history passes through GPU completion.
 * @param options Device settings.
 */
void BenchmarkOfficialAfterimage(const IsolatedOptions& options);

}  // namespace XOS::Nerion::test

#endif
