/**
 * @file mesh-instance-bench.h
 * @brief Exercise native triangle batches beyond the backend buffer limits.
 */

#ifndef NXR_BENCHMARK_TESTS_MESH_INSTANCE_BENCH_H
#define NXR_BENCHMARK_TESTS_MESH_INSTANCE_BENCH_H

namespace XOS::Nerion {
class Isolated;
struct IsolatedOptions;
}

namespace XOS::Nerion::test {

/**
 * @brief Compare instanced forward draws to the same ordinary meshes and optionally time both.
 * @param renderer Device used at the same resolution and output transform in each mode.
 * @param measure Whether to log sampled rendering and synchronous readback times.
 */
void VerifyMeshBatches(Isolated& renderer, bool measure);

/**
 * @brief Compare native program builds for distinct materials with equivalent PBR features.
 * @param options Backend and local graphics driver used for the isolated device.
 */
void VerifyPbrPipelineReuse(const IsolatedOptions& options);

/**
 * @brief Exercise eviction order and pending submissions with a small forward cache.
 * @param options Backend and context configuration for this standalone test.
 */
void VerifyForwardPipelineLru(const IsolatedOptions& options);

}  // namespace XOS::Nerion::test
#endif
