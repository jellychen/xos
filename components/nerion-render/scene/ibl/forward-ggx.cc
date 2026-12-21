/**
 * @file forward-ggx.cc
 * @brief Host storage for the forward integrator's reflection and transmission grids.
 */

#include "forward-ggx.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Access the generated optical tables without per-frame integration.
 * @return Pairs of binary16 coefficients with static lifetime.
 */
const std::array<std::uint32_t, 3584>& ForwardGgx() noexcept {
    /*
     * Offline integration uses deterministic sequences and quadrature.
     * A fixed extent protects the fragment shader offsets on every device.
     */
    static constexpr std::array<std::uint32_t, 3584> data{
#include "forward-ggx.inc"
    };
    return data;
}

}  // namespace XOS::Nerion::Detail
