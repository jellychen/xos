/**
 * @file depth-function-index.h
 * @brief Constants shared by the native depth function tables.
 */

#ifndef NXR_RENDER_ADAPTER_DEPTH_FUNCTION_INDEX_H
#define NXR_RENDER_ADAPTER_DEPTH_FUNCTION_INDEX_H

#include "../scene/material/depth-function.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Number of supported material comparisons.
 */
inline constexpr unsigned kDepthFunctions = unsigned(DepthFunction::ALWAYS) + 1;

/**
 * @brief Resolve the material comparison to a valid native table index.
 * @param function Comparison requested by the draw.
 * @return The comparison's index, or the regular less-or-equal index for an invalid value.
 */
[[nodiscard]] constexpr unsigned DepthFunctionIndex(DepthFunction function) noexcept {
    const auto index = static_cast<unsigned>(function);
    return index < kDepthFunctions ? index : unsigned(DepthFunction::LESS_EQUAL);
}

}  // namespace XOS::Nerion::Detail
#endif
