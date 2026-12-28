/**
 * @file rigid.h
 * @brief Compare rigid motion kernels with Warp CPU.
 */

#ifndef BENCHMARK_PARALLIX_RIGID_H
#define BENCHMARK_PARALLIX_RIGID_H

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>

#include <cstdint>
#include <iosfwd>
#include <vector>

namespace XOS::Parallix {

/**
 * @brief Build typed f32 quaternion, rotation and rigid transform probes.
 * @param lanes Number of examples per group.
 * @return Kernels in reference order.
 * @throws std::logic_error For invalid shapes or derivative results.
 */
[[nodiscard]] std::vector<Kernel> RigidProbes(unsigned lanes = 37);

/**
 * @brief Compare every forward and gradient word with the compact Warp CPU reference.
 * @param computer Selected device.
 * @throws std::runtime_error For an invalid reference or any differing bits.
 */
void TestRigid(const Computer& computer);

/**
 * @brief Compare large randomized rigid workloads with independent Warp CPU derivatives.
 * @param computer Selected device.
 * @param input Binary payload after the common stress header.
 * @param seed Input seed for diagnostics.
 * @param lanes Examples per group.
 * @param blocks Number of groups in the stream.
 * @return Number of differing raw words.
 * @throws std::runtime_error For malformed layouts or failed dispatch.
 */
[[nodiscard]] std::size_t TestRigidStress(
    const Computer& computer,
    std::istream&   input,
    std::uint32_t   seed,
    std::uint32_t   lanes,
    std::uint32_t   blocks);

}  // namespace XOS::Parallix

#endif
