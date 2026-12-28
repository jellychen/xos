/**
 * @file ao-depth-tests.h
 * @brief Regression checks for the camera depth read by forward occlusion graphs.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_AO_DEPTH_TESTS_H
#define NXR_BENCHMARK_NERION_RENDER_AO_DEPTH_TESTS_H

namespace XOS::Nerion::Test {

/**
 * @brief Check camera projection, visibility, pose edits and depth texture reuse.
 * @throws std::exception On incorrect coverage, depth, texture settings or stale data.
 */
void CheckVisibilityDepth();

}  // namespace XOS::Nerion::Test

#endif  // NXR_BENCHMARK_NERION_RENDER_AO_DEPTH_TESTS_H
