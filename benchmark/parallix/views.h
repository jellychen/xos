/**
 * @file views.h
 * @brief Exercise independently sized bindings and non-contiguous arrays on every target.
 */

#ifndef BENCHMARK_PARALLIX_VIEWS_H
#define BENCHMARK_PARALLIX_VIEWS_H

#include <parallix/core/computer.h>
#include <parallix/core/ir/kernel.h>

#include <array>
#include <string_view>

namespace XOS::Parallix {

/**
 * @brief Sampling order shared with the independent Warp fixture.
 */
inline constexpr std::array<std::string_view, 9> kSamplers{
    "sample_triangle",
    "sample_unit_ring",
    "sample_unit_disk",
    "sample_unit_square",
    "sample_unit_hemisphere_surface",
    "sample_unit_hemisphere",
    "sample_unit_sphere_surface",
    "sample_unit_sphere",
    "sample_unit_cube"};

/**
 * @brief Record every supported geometric sampler on a shared stream.
 * @return A two-dimensional kernel with one output column per component.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Kernel Sampling();

/**
 * @brief Record a matrix product driven by the runtime inner dimension.
 * @return Reusable logical kernel.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Kernel ViewProduct();

/**
 * @brief Record nearest, any-hit and intersection count queries over a batch of rays.
 * @return Reusable logical kernel.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Kernel RayBatch();

/**
 * @brief Exercise unsigned mesh proximity, interpolation and exact sphere contact.
 * @return Device program producing seven independent outputs.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Kernel MeshContacts();

/**
 * @brief Record table search, cubic interpolation and discrete sampling.
 * @return A graph with independent array sizes.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Kernel Lookup();

/**
 * @brief Check dense and strided layouts against Warp and native expectations.
 * @param computer Execution device under test.
 * @throws std::runtime_error For invalid results or absent fixtures.
 */
void TestViews(const Computer& computer);

/**
 * @brief Compare axis and parity classification of a closed mesh.
 * @return Query signs and oriented distance.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Kernel SignedDistance();

}  // namespace XOS::Parallix

#endif
