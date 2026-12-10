/**
 * @file official-obj.h
 * @brief Capture and time the original Three.js OBJ and MTL example.
 */

#ifndef NXR_BENCHMARK_OFFICIAL_OBJ_H
#define NXR_BENCHMARK_OFFICIAL_OBJ_H

#include "../../components/nerion/isolated.h"

#include <filesystem>

namespace XOS::Nerion::test {

/**
 * @brief Capture the original textured OBJ under its camera-mounted light.
 * @param renderer Device used to capture the three selected poses.
 * @param model Original male02.obj path next to its MTL and textures.
 * @return Top-down comparison sheet in pose order.
 */
[[nodiscard]] Image CaptureOfficialObj(Isolated& renderer, const std::filesystem::path& model);

/**
 * @brief Measure the matching scene update through GPU completion.
 * @param options Backend selection for the timed run.
 * @param model Original male02.obj path, loaded before warmup.
 */
void BenchmarkOfficialObj(const IsolatedOptions& options, const std::filesystem::path& model);

}  // namespace XOS::Nerion::test

#endif
