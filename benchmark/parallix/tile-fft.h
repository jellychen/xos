/**
 * @file tile-fft.h
 * @brief Verify distributed complex transforms against Warp.
 */

#ifndef BENCHMARK_PARALLIX_TILE_FFT_H
#define BENCHMARK_PARALLIX_TILE_FFT_H

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>

#include <set>
#include <string_view>
#include <vector>

namespace XOS::Parallix {

/**
 * @brief Record forward and inverse complex transform kernels.
 * @param names Optional set of operations exercised by name.
 * @return Forward kernel followed by inverse kernel with matching storage names.
 * @throws std::logic_error For invalid recording operations or result arity.
 */
[[nodiscard]] std::vector<Kernel> TileFftProbes(std::set<std::string_view>* names = nullptr);

/**
 * @brief Compare both directions and their composition with the Warp CPU fixture.
 * @param computer Selected adapter.
 * @throws std::runtime_error For a malformed fixture or numerical mismatch.
 */
void TestTileFft(const Computer& computer);

}  // namespace XOS::Parallix

#endif
