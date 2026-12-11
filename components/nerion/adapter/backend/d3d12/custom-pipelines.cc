/**
 * @file custom-pipelines.cc
 * @brief Compile and cache native stages for D3D12 authored fullscreen effects.
 */

#include "custom-pipelines.h"
#include "../../../postprocess/fullscreen-shader.h"
#include "shader/postprocess/custom.h"

#include <d3dcompiler.h>
#include <string_view>

namespace XOS::Nerion::Detail::D3D {
namespace {

/**
 * @brief Compile one application stage and preserve the native diagnostic on failure.
 * @param source Complete HLSL source, without filesystem includes.
 * @param entry Entry point required by the fullscreen interface.
 * @param profile Native Shader Model 5.0 profile for the selected stage.
 * @return Owned DXBC for the requested entry point.
 */
ComPtr<ID3DBlob> Compile(std::string_view source, const char* entry, const char* profile) {
    ComPtr<ID3DBlob> bytecode;
    ComPtr<ID3DBlob> errors;
    const auto       result = D3DCompile(
        source.data(),
        source.size(),
        "nerion-custom-post",
        nullptr,
        nullptr,
        entry,
        profile,
        D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3,
        0,
        &bytecode,
        &errors);
    if (FAILED(result) && errors) {
        throw std::runtime_error(
            std::string{"D3D12 "} + entry + ": " +
            static_cast<const char*>(errors->GetBufferPointer()));
    }
    Check(result, entry);
    return bytecode;
}

}  // namespace

/**
 * @brief Defer native setup until the first application shader is used.
 * @param device Owner of root signatures and pipeline objects.
 * @param capacity Cache budget applied at submission boundaries.
 */
CustomPipelines::CustomPipelines(ID3D12Device* device, std::size_t capacity)
    : device_(device), capacity_(capacity) {
}

/**
 * @brief Keep bytecode independent from target format while guarding recycled program identities.
 * @param shader Author's immutable stages. The current frame owns them through preparation.
 * @param format Linear HDR or normalized color used by the pass.
 * @return Borrowed PSO, retained separately by submitted frame slots.
 */
ID3D12PipelineState* CustomPipelines::Get(
    const std::shared_ptr<const FullscreenShader>& shader,
    DXGI_FORMAT                                    format) {
    const auto& fragment = shader->Fragment().d3d12_;
    if (fragment.empty()) {
        throw std::invalid_argument("NXR custom post shader has no D3D12 fragment stage");
    }
    PrepareRoot();
    const auto key   = reinterpret_cast<std::uintptr_t>(shader.get());
    auto&      entry = entries_.Use(key);
    try {
        /*
         * An application can destroy a program and construct another at the same address.
         * A weak owner detects reuse without extending its CPU lifetime.
         */
        if (entry.owner_.expired()) {
            const auto& authoredVertex = shader->Vertex().d3d12_;
            if (authoredVertex.empty() && !default_vertex_) {
                default_vertex_ = Compile(kDefaultShaderVertex, "NxrShaderVertex", "vs_5_0");
            }
            entry = {
                shader,
                authoredVertex.empty() ? default_vertex_
                                       : Compile(authoredVertex, "NxrShaderVertex", "vs_5_0"),
                Compile(fragment, "NxrShaderFragment", "ps_5_0"),
                {}};
        }
        auto& pipeline = entry.pipelines_[format == DXGI_FORMAT_R16G16B16A16_FLOAT];
        if (!pipeline) {
            pipeline = Build(entry, format);
        }
        return pipeline.Get();
    } catch (...) {
        entries_.Erase(key);
        throw;
    }
}

/**
 * @brief Assign contiguous HLSL registers while reusing per-image heap descriptors.
 */
void CustomPipelines::PrepareRoot() {
    if (root_) {
        return;
    }
    constexpr auto         kTableCount = image_roots_.size() + sampler_roots_.size();
    D3D12_ROOT_PARAMETER   parameters[1 + kTableCount]{};
    D3D12_DESCRIPTOR_RANGE ranges[kTableCount]{};
    parameters[controls_root_].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[controls_root_].Constants     = {0, 0, 32};

    /*
     * Separate root tables can reference the same heap entry when an auxiliary slot
     * defaults to the primary image or shares immutable pixel storage with another slot.
     */
    for (UINT index = 0; index < kTableCount; ++index) {
        const bool image          = index < image_roots_.size();
        const UINT shaderRegister = image ? index : index - UINT(image_roots_.size()) + 1u;
        const UINT root      = image ? image_roots_[index] : sampler_roots_[shaderRegister - 1];
        auto&      parameter = parameters[root];
        ranges[index]        = {
            image ? D3D12_DESCRIPTOR_RANGE_TYPE_SRV : D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,
            1,
            shaderRegister,
            0,
            0};
        parameter.ParameterType    = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameter.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        parameter.DescriptorTable  = {1, &ranges[index]};
    }

    /*
     * The primary image always samples clamp-linear. Auxiliary images use independent
     * samplers from the existing device cache, including defaulted slots.
     */
    D3D12_STATIC_SAMPLER_DESC sampler{};
    sampler.Filter   = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.ComparisonFunc                                 = D3D12_COMPARISON_FUNC_ALWAYS;
    sampler.ShaderVisibility                               = D3D12_SHADER_VISIBILITY_PIXEL;
    sampler.MaxAnisotropy                                  = 1;
    sampler.MaxLOD                                         = 0;
    const D3D12_ROOT_SIGNATURE_DESC description{
        UINT(std::size(parameters)), parameters, 1, &sampler, D3D12_ROOT_SIGNATURE_FLAG_NONE};
    ComPtr<ID3DBlob> encoded;
    Check(
        D3D12SerializeRootSignature(&description, D3D_ROOT_SIGNATURE_VERSION_1, &encoded, nullptr),
        "serialize custom post root signature");
    Check(
        device_->CreateRootSignature(
            0, encoded->GetBufferPointer(), encoded->GetBufferSize(), IID_PPV_ARGS(&root_)),
        "create custom post root signature");
}

/**
 * @brief Create a fullscreen pipeline that replaces color and relies on vertex IDs for input.
 * @param entry Compiled shader stages that share the custom root layout.
 * @param format Destination color format.
 * @return Native pipeline with no depth or blending.
 */
ComPtr<ID3D12PipelineState> CustomPipelines::Build(const Entry& entry, DXGI_FORMAT format) const {
    D3D12_GRAPHICS_PIPELINE_STATE_DESC descriptor{};
    descriptor.pRootSignature = root_.Get();
    descriptor.VS             = {entry.vertex_->GetBufferPointer(), entry.vertex_->GetBufferSize()};
    descriptor.PS = {entry.fragment_->GetBufferPointer(), entry.fragment_->GetBufferSize()};
    descriptor.RasterizerState.FillMode        = D3D12_FILL_MODE_SOLID;
    descriptor.RasterizerState.CullMode        = D3D12_CULL_MODE_NONE;
    descriptor.RasterizerState.DepthClipEnable = TRUE;
    auto& color                                = descriptor.BlendState.RenderTarget[0];
    color.SrcBlend = color.SrcBlendAlpha = D3D12_BLEND_ONE;
    color.DestBlend = color.DestBlendAlpha = D3D12_BLEND_ZERO;
    color.BlendOp = color.BlendOpAlpha     = D3D12_BLEND_OP_ADD;
    color.RenderTargetWriteMask            = D3D12_COLOR_WRITE_ENABLE_ALL;
    descriptor.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    descriptor.SampleMask                  = UINT_MAX;
    descriptor.PrimitiveTopologyType       = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    descriptor.NumRenderTargets            = 1;
    descriptor.RTVFormats[0]               = format;
    descriptor.SampleDesc.Count            = 1;
    ComPtr<ID3D12PipelineState> result;
    Check(
        device_->CreateGraphicsPipelineState(&descriptor, IID_PPV_ARGS(&result)),
        "create custom post pipeline");
    return result;
}

/**
 * @brief Release old authored bytecode and pipelines after the frame retains its references.
 */
void CustomPipelines::Trim() noexcept {
    entries_.Trim(capacity_, [](auto&) noexcept {});
}

}  // namespace XOS::Nerion::Detail::D3D
