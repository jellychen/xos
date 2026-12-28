/**
 * @file textures.h
 * @brief Check packed textures and differentiable sampling.
 */

#ifndef BENCHMARK_PARALLIX_TEXTURES_H
#define BENCHMARK_PARALLIX_TEXTURES_H

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>

#include <set>

namespace XOS::Parallix {

/**
 * @brief Record sampling and gradient probes.
 * @param names Optional inventory of exercised Warp names.
 * @return One graph per texture layout.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] std::vector<Kernel> TextureProbes(std::set<std::string_view>* names = nullptr);

/**
 * @brief Compare packed levels, samples and gradients with Warp CPU.
 * @param computer Selected backend.
 * @throws std::runtime_error For invalid references or inconsistent device results.
 */
void TestTextures(const Computer& computer);

}  // namespace XOS::Parallix

#endif
