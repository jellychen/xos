/**
 * @file mesh-instance-bench.h
 * @brief Exercise native triangle batches beyond the backend buffer limits.
 */

#ifndef NXR_BENCHMARK_TESTS_MESH_INSTANCE_BENCH_H
#define NXR_BENCHMARK_TESTS_MESH_INSTANCE_BENCH_H

namespace XOS::Nerion {
class Isolated;
}

namespace XOS::Nerion::test {

/**
 * @brief Compare instanced forward draws to the same ordinary meshes and optionally time both.
 * @param renderer Device used at the same resolution and output transform in each mode.
 * @param measure Whether to log sampled rendering and synchronous readback times.
 */
void VerifyMeshBatches(Isolated& renderer, bool measure);

}  // namespace XOS::Nerion::test
#endif
