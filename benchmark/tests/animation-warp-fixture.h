/**
 * @file animation-warp-fixture.h
 * @brief Regression coverage for phase-matched action crossfades.
 */

#ifndef NXR_BENCHMARK_TESTS_ANIMATION_WARP_FIXTURE_H
#define NXR_BENCHMARK_TESTS_ANIMATION_WARP_FIXTURE_H

namespace XOS::Nerion::test {

/**
 * @brief Check stepped and sought poses across a fade between different clip lengths.
 * @throws std::runtime_error When a playback phase or blend weight is incorrect.
 */
void VerifyAnimationWarp();

/**
 * @brief Exercise loop boundaries, repeat limits, layer pauses, and restart behavior.
 * @throws std::runtime_error When an action samples the wrong phase or retains the wrong weight.
 */
void VerifyAnimationLoops();

/**
 * @brief Check loop and completion events, including transitions started by a callback.
 */
void VerifyAnimationEvents();

}  // namespace XOS::Nerion::test
#endif
