/**
 * @file rect-area-tables.h
 * @brief Immutable linearly transformed cosine data shared by the graphics backends.
 */

#ifndef NXR_RENDER_ADAPTER_RECT_AREA_TABLES_H
#define NXR_RENDER_ADAPTER_RECT_AREA_TABLES_H

#include <array>
#include <cstdint>

namespace XOS::Nerion::Detail {

/**
 * @brief Binary16 pairs packed into three 16 KiB uniform blocks.
 * @details The first two blocks contain the 64 × 64 matrix fit, split after row 31.
 * The last block contains the two Fresnel coefficients per texel.
 * @return Process-lifetime immutable blocks in texture row order.
 */
[[nodiscard]] const std::array<std::array<std::uint32_t, 4096>, 3>& RectAreaTables() noexcept;

}  // namespace XOS::Nerion::Detail
#endif
