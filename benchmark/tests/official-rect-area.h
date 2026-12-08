/**
 * @file official-rect-area.h
 * @brief Native port of the r187 rectangular-light example.
 */

#ifndef NXR_BENCHMARK_OFFICIAL_RECT_AREA_H
#define NXR_BENCHMARK_OFFICIAL_RECT_AREA_H

#include "../../components/nerion/isolated.h"

namespace XOS::Nerion::test {

/**
 * @brief Capture three poses of the stock animated rectangular lights.
 * @param renderer Graphics device used for the rendering and capture.
 * @return Vertically stacked frames for byte-level comparison with the official page.
 */
[[nodiscard]] Image CaptureOfficialRectArea(Isolated& renderer);

/**
 * @brief Measure 100 continuous frames of the same rectangular-light workload.
 * @param options Native backend selection and rendering settings.
 */
void BenchmarkOfficialRectArea(const IsolatedOptions& options);

}  // namespace XOS::Nerion::test
#endif
