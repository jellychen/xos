/**
 * @file adjustment-tests.h
 * @brief Check animated graph signals against independent numerical expectations.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_ADJUSTMENT_TESTS_H
#define NXR_BENCHMARK_NERION_RENDER_ADJUSTMENT_TESTS_H

namespace XOS::Nerion::Test {

/**
 * @brief Verify mapping, rotation, normal projection and spatial sampling.
 * @throws std::runtime_error For incorrect dynamic or inactive inputs.
 */
void CheckSpatialNodes();

/**
 * @brief Verify gamma, HSV adjustment and channel curve behavior.
 * @throws std::runtime_error For altered colors, layouts or snapshots.
 */
void CheckColorAdjustments();

/**
 * @brief Exercise random curve chains and retained snapshots against double-precision grids.
 * @throws std::runtime_error For an incorrect binding or a numerical mismatch.
 */
void CheckCurveStress();

/**
 * @brief Write smooth curve controls and sampled tables as JSON lines.
 * @throws std::runtime_error If a published curve has no lookup program.
 */
void ExportCurveTables();

}

#endif
