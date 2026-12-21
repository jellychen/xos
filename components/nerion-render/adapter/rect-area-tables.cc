/**
 * @file rect-area-tables.cc
 * @brief Exposes the shared coefficients for the LTC area-light integral.
 */

#include "rect-area-tables.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Return the fitted 64 × 64 matrix and Fresnel coefficients as aligned word blocks.
 * @return Immutable storage with 16 KiB per block, compatible with minimum GLES uniform limits.
 */
const std::array<std::array<std::uint32_t, 4096>, 3>& RectAreaTables() noexcept {
    // Keep the numeric data in one translation unit and reuse the same table on all devices.
    alignas(16) static constexpr std::array<std::array<std::uint32_t, 4096>, 3> kTables{{
#include "rect-area-tables.inc"
    }};
    return kTables;
}

}  // namespace XOS::Nerion::Detail
