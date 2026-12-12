/**
 * @file blend-state.cc
 * @brief Translate resolved blend factors and split constants without another render pass.
 */

#include "blend-state.h"

namespace XOS::Nerion::Detail::D3D {
namespace {

/**
 * @brief Classify constant RGB factors separately from per-fragment or destination factors.
 * @param factor Resolved RGB or alpha multiplier.
 * @return True for the material's constant color and its complement.
 */
[[nodiscard]] constexpr bool UsesConstantColor(MaterialBlendFactor factor) noexcept {
    return factor == MaterialBlendFactor::CONSTANT_COLOR ||
           factor == MaterialBlendFactor::ONE_MINUS_CONSTANT_COLOR;
}

/**
 * @brief Detect multipliers that consume the material's constant alpha component.
 * @param factor Resolved RGB or alpha multiplier.
 * @return True for the material's constant alpha and its complement.
 */
[[nodiscard]] constexpr bool UsesConstantAlpha(MaterialBlendFactor factor) noexcept {
    return factor == MaterialBlendFactor::CONSTANT_ALPHA ||
           factor == MaterialBlendFactor::ONE_MINUS_CONSTANT_ALPHA;
}

}  // namespace

/**
 * @brief Resolve RGB and alpha constants using one hardware constant on each draw.
 * @param custom Authored linear blend rules and independent alpha constant.
 * @param format Destination format used by the color attachment.
 * @return Canonical fixed rules, hardware constant and any source color multiplier.
 */
BlendBinding ResolveCustomBlend(const MaterialCustomBlend& custom, DXGI_FORMAT format) noexcept {
    using enum MaterialBlendFactor;
    auto         factors = MaterialBlendFactors(MaterialBlendMode::CUSTOM, &custom);
    BlendBinding result;
    const auto   value = MaterialBlendConstant(custom.constant_);
    if ((UsesConstantColor(factors.source_rgb_) && UsesConstantAlpha(factors.destination_rgb_)) ||
        (UsesConstantAlpha(factors.source_rgb_) && UsesConstantColor(factors.destination_rgb_))) {
        /*
         * Older output mergers expose one RGB vector. Reserve it for the destination term
         * and apply the source term in the fragment shader. The remaining destination
         * factor is constant and never observes the scaled fragment color.
         */
        const auto factor = factors.source_rgb_;
        auto scale = UsesConstantAlpha(factor) ? std::array{value[3], value[3], value[3], 0.0f}
                                               : std::array{value[0], value[1], value[2], 0.0f};
        if (factor == ONE_MINUS_CONSTANT_ALPHA || factor == ONE_MINUS_CONSTANT_COLOR) {
            for (unsigned component = 0; component < 3; ++component) {
                scale[component] = 1.0f - scale[component];
            }
        }
        /*
         * Match normalized output-merger clamping before emulating the source
         * factor. Both byte channel orders use the same normalized range.
         */
        scale[3] =
            float(format == DXGI_FORMAT_R8G8B8A8_UNORM || format == DXGI_FORMAT_B8G8R8A8_UNORM);
        result.source_scale_ = scale;
        factors.source_rgb_  = ONE;
    }
    if (UsesConstantAlpha(factors.source_rgb_) || UsesConstantAlpha(factors.destination_rgb_)) {
        /*
         * The only RGB constant left is scalar. Broadcast it into the native blend vector.
         */
        result.constant_     = std::array{value[3], value[3], value[3], value[3]};
        const auto broadcast = [](MaterialBlendFactor factor) {
            return factor == CONSTANT_ALPHA             ? CONSTANT_COLOR
                   : factor == ONE_MINUS_CONSTANT_ALPHA ? ONE_MINUS_CONSTANT_COLOR
                                                        : factor;
        };
        factors.source_rgb_      = broadcast(factors.source_rgb_);
        factors.destination_rgb_ = broadcast(factors.destination_rgb_);
    } else if (
        UsesConstantColor(factors.source_rgb_) || UsesConstantColor(factors.destination_rgb_) ||
        UsesConstantAlpha(factors.source_alpha_) || UsesConstantAlpha(factors.destination_alpha_)) {
        result.constant_ = value;
    }
    result.key_ = factors.Key();
    return result;
}

/**
 * @brief Decode the fixed pipeline key using the shared factor and equation numbering.
 * @param key Packed MaterialBlendState key, with constants stored in dynamic state.
 * @param colorWrite True when color updates participate in the selected pass.
 * @return Native attachment state suitable for creating a cached graphics PSO.
 */
D3D12_RENDER_TARGET_BLEND_DESC NativeBlend(std::uint32_t key, bool colorWrite) noexcept {
    constexpr std::array<D3D12_BLEND, kMaterialBlendFactors> kFactors{
        D3D12_BLEND_ZERO,
        D3D12_BLEND_ONE,
        D3D12_BLEND_INV_SRC_ALPHA,
        D3D12_BLEND_INV_SRC_COLOR,
        D3D12_BLEND_DEST_COLOR,
        D3D12_BLEND_SRC_COLOR,
        D3D12_BLEND_SRC_ALPHA,
        D3D12_BLEND_DEST_ALPHA,
        D3D12_BLEND_INV_DEST_ALPHA,
        D3D12_BLEND_INV_DEST_COLOR,
        D3D12_BLEND_SRC_ALPHA_SAT,
        D3D12_BLEND_BLEND_FACTOR,
        D3D12_BLEND_INV_BLEND_FACTOR,
        D3D12_BLEND_BLEND_FACTOR,
        D3D12_BLEND_INV_BLEND_FACTOR};
    constexpr std::array<D3D12_BLEND_OP, kMaterialBlendEquations> kOperations{
        D3D12_BLEND_OP_ADD,
        D3D12_BLEND_OP_SUBTRACT,
        D3D12_BLEND_OP_REV_SUBTRACT,
        D3D12_BLEND_OP_MIN,
        D3D12_BLEND_OP_MAX};
    return {
        .BlendEnable           = key != BlendKey(MaterialBlendMode::NONE),
        .SrcBlend              = kFactors[key & 15],
        .DestBlend             = kFactors[(key >> 4) & 15],
        .BlendOp               = kOperations[(key >> 16) & 7],
        .SrcBlendAlpha         = kFactors[(key >> 8) & 15],
        .DestBlendAlpha        = kFactors[(key >> 12) & 15],
        .BlendOpAlpha          = kOperations[(key >> 19) & 7],
        .LogicOp               = D3D12_LOGIC_OP_NOOP,
        .RenderTargetWriteMask = static_cast<UINT8>(colorWrite ? D3D12_COLOR_WRITE_ENABLE_ALL : 0)};
}

}  // namespace XOS::Nerion::Detail::D3D
