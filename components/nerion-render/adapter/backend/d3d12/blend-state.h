/**
 * @file blend-state.h
 * @brief Resolve shared premultiplied material blending to D3D12 output-merger state.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_BLEND_STATE_H
#define NXR_RENDER_ADAPTER_D3D12_BLEND_STATE_H

#include "../../material-blend-state.h"
#include "graphics.h"

#include <optional>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Pack built-in resolved blend rules into the same identity used by custom materials.
 * @param mode Built-in material blend mode or CUSTOM with its default rules.
 * @return Native identity without the dynamic blend constant.
 */
[[nodiscard]] constexpr std::uint32_t BlendKey(MaterialBlendMode mode) noexcept {
    return MaterialBlendFactors(mode).Key();
}

/**
 * @brief Separate fixed blend rules from draw-time constants bound alongside the surface state.
 */
struct BlendBinding {
    /**
     * @brief Resolved output-merger factors and equations, independent of constant values.
     */
    std::uint32_t key_{BlendKey(MaterialBlendMode::NONE)};

    /**
     * @brief RGBA blend constant required by the output merger, empty for implicit factors.
     */
    std::optional<std::array<float, 4>> constant_;

    /**
     * @brief Source RGB multiplier when the two RGB terms need different constant components.
     * @details W selects normalized-render-target clamping before multiplication.
     */
    std::optional<std::array<float, 4>> source_scale_;
};

/**
 * @brief Resolve a custom material against the constant vector available to portable D3D12.
 * @param custom Authored factors, equations and dynamic RGBA constant.
 * @param format Active color target format determining whether source RGB is normalized.
 * @return Fixed blend identity and optional values to bind for that draw.
 */
[[nodiscard]] BlendBinding ResolveCustomBlend(
    const MaterialCustomBlend& custom,
    DXGI_FORMAT                format) noexcept;

/**
 * @brief Build a native color attachment from the canonical packed factors.
 * @param key Resolved blend identity returned by BlendKey or ResolveCustomBlend.
 * @param colorWrite True to write all color components, false to preserve the attachment.
 * @return Native blend description retaining independent RGB and alpha operations.
 */
[[nodiscard]] D3D12_RENDER_TARGET_BLEND_DESC NativeBlend(
    std::uint32_t key,
    bool          colorWrite) noexcept;

}  // namespace XOS::Nerion::Detail::D3D
#endif
