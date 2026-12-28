/**
 * @file device-bvh.h
 * @brief Check device construction, fused traversal and borrowed buffers.
 */

#ifndef BENCHMARK_PARALLIX_DEVICE_BVH_H
#define BENCHMARK_PARALLIX_DEVICE_BVH_H

#include <parallix/core/device-bvh.h>

namespace XOS::Parallix {

/**
 * @brief Read all indexed corner attributes and intersect the first face.
 * @param tree Optional device plan. Otherwise use a host word table.
 * @return One output array for six corner records and one ray distance.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Kernel IndexedProbe(const DeviceBvh* tree = nullptr);

/**
 * @brief Trace through a freshly built hierarchy.
 * @param tree Geometry construction plan.
 * @return Ray parameter, face and intersection count.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Kernel DeviceTrace(const DeviceBvh& tree);

/**
 * @brief Verify compact topology, device queries and borrowed span launches.
 * @param computer Backend under test.
 * @throws std::runtime_error For inconsistent results.
 */
void TestDeviceBvh(const Computer& computer);

/**
 * @brief Time device construction and traversal over a moving set of triangles.
 * @param computer Selected compute adapter.
 * @throws std::runtime_error For a stale or incorrect intersection.
 */
void MeasureDeviceBvh(const Computer& computer);

}  // namespace XOS::Parallix

#endif
