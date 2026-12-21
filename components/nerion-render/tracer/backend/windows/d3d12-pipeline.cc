/**
 * @file d3d12-pipeline.cc
 * @brief Compile the Windows path shader for software traversal or DXR 1.1.
 */

#include "d3d12-pipeline.h"
#include "directx-tracer.h"
#include "../../trace-exception.h"

#include <windows/shader/trace-sources.h>

#include <array>
#include <memory>
#include <vector>

#if __has_include(<dxcapi.h>)
#include <dxcapi.h>
#endif

namespace XOS::Nerion::Detail {
namespace {

using Microsoft::WRL::ComPtr;

#if __has_include(<dxcapi.h>)
/**
 * @brief Resolve the optional DXIL compiler from the application or system directory.
 * @return Factory function retained for the process, or null when unavailable.
 */
DxcCreateInstanceProc Compiler() noexcept {
    static const std::unique_ptr<std::remove_pointer_t<HMODULE>, decltype(&FreeLibrary)> library{
        LoadLibraryExW(L"dxcompiler.dll", nullptr, LOAD_LIBRARY_SEARCH_DEFAULT_DIRS), FreeLibrary};
    return library ? reinterpret_cast<DxcCreateInstanceProc>(
                         GetProcAddress(library.get(), "DxcCreateInstance"))
                   : nullptr;
}
#endif

/**
 * @brief Compile one DXR program and preserve compiler diagnostics on failure.
 * @return Owned bytes independent of the lifetime of the compiler objects.
 * @throws std::runtime_error On missing compiler or rejected HLSL.
 */
std::vector<std::byte> CompileRayQueries() {
#if __has_include(<dxcapi.h>)
    if (const auto create = Compiler()) {
        ComPtr<IDxcCompiler3> compiler;
        RequireDirectX(
            create(CLSID_DxcCompiler, IID_PPV_ARGS(compiler.GetAddressOf())), "DXC compiler");

        /*
         * Keep the original HLSL language version and select the inline query branch only for
         * shader model 6.5. The SM5 bytecode remains usable on older compute devices.
         */
        const DxcBuffer source{kDirectXPathSource, sizeof(kDirectXPathSource) - 1, DXC_CP_UTF8};
        std::array      arguments{
            L"-E",
            L"main",
            L"-T",
            L"cs_6_5",
            L"-HV",
            L"2018",
            L"-D",
            L"NXR_RENDER_INLINE_DXR=1",
            L"-O3"};
        ComPtr<IDxcResult> result;
        RequireDirectX(
            compiler->Compile(
                &source,
                arguments.data(),
                UINT(arguments.size()),
                nullptr,
                IID_PPV_ARGS(result.GetAddressOf())),
            "DXC compile");
        HRESULT status{};
        RequireDirectX(result->GetStatus(&status), "DXC result");
        if (FAILED(status)) {
            ComPtr<IDxcBlobEncoding> errors;
            if (SUCCEEDED(result->GetErrorBuffer(errors.GetAddressOf())) && errors) {
                throw std::runtime_error(std::string{
                    static_cast<const char*>(errors->GetBufferPointer()), errors->GetBufferSize()});
            }
            RequireDirectX(status, "DXC path shader");
        }
        ComPtr<IDxcBlob> object;
        RequireDirectX(result->GetResult(object.GetAddressOf()), "DXIL object");
        const auto* begin = static_cast<const std::byte*>(object->GetBufferPointer());
        return {begin, begin + object->GetBufferSize()};
    }
#endif
    throw TraceException{
        TraceError::BACKEND_UNAVAILABLE, "DXR requires the DirectX Shader Compiler"};
}

}

/**
 * @brief Require the compiler, native ray query tier and device shader model together.
 * @param device Hardware device selected through DXGI.
 * @return True only for a matching DXR path.
 */
bool SupportsInlineQueries(ID3D12Device& device) noexcept {
#if __has_include(<dxcapi.h>)
    D3D12_FEATURE_DATA_D3D12_OPTIONS5 options{};
    D3D12_FEATURE_DATA_SHADER_MODEL   model{D3D_SHADER_MODEL_6_5};
    return Compiler() &&
           SUCCEEDED(device.CheckFeatureSupport(
               D3D12_FEATURE_D3D12_OPTIONS5, &options, sizeof(options))) &&
           options.RaytracingTier >= D3D12_RAYTRACING_TIER_1_1 &&
           SUCCEEDED(
               device.CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &model, sizeof(model))) &&
           model.HighestShaderModel >= D3D_SHADER_MODEL_6_5;
#else
    (void)device;
    return false;
#endif
}

/**
 * @brief Match the path shader's dispatch constants, scene, hierarchy, triangles and output.
 * @param device Device that will own this root.
 * @return Owned compute root signature.
 * @throws TraceException If the device rejects the root layout.
 */
ComPtr<ID3D12RootSignature> CreateTraceRoot(ID3D12Device& device) {
    /*
     * Root descriptors bind raw byte-address buffers. Slot t2 becomes an acceleration
     * structure SRV on DXR devices, with no descriptor-heap aliasing between jobs.
     */
    std::array<D3D12_ROOT_PARAMETER, 5> slots{};
    slots[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    slots[0].Constants     = {4, 0, 12};
    constexpr std::array<UINT, 3> kInputs{0, 2, 3};
    for (std::size_t i = 0; i < kInputs.size(); ++i) {
        slots[i + 1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        slots[i + 1].Descriptor    = {kInputs[i], 0};
    }
    slots[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
    slots[4].Descriptor    = {1, 0};
    D3D12_ROOT_SIGNATURE_DESC desc{};
    desc.NumParameters = UINT(slots.size());
    desc.pParameters   = slots.data();
    ComPtr<ID3DBlob> layout;
    RequireDirectX(
        D3D12SerializeRootSignature(
            &desc, D3D_ROOT_SIGNATURE_VERSION_1, layout.GetAddressOf(), nullptr),
        "Serialize trace root");
    ComPtr<ID3D12RootSignature> root;
    RequireDirectX(
        device.CreateRootSignature(
            0,
            layout->GetBufferPointer(),
            layout->GetBufferSize(),
            IID_PPV_ARGS(root.GetAddressOf())),
        "Create trace root");
    return root;
}

/**
 * @brief Reuse bytecode between jobs while keeping the pipeline device-local.
 * @param device Active job device.
 * @param root Compatible compute layout.
 * @param hardware Whether the shader issues inline DXR queries.
 * @return Compute pipeline retained for this job.
 * @throws std::runtime_error If bytecode generation or creation fails.
 */
ComPtr<ID3D12PipelineState>
CreateTracePipeline(ID3D12Device& device, ID3D12RootSignature& root, bool hardware) {
    D3D12_COMPUTE_PIPELINE_STATE_DESC desc{};
    desc.pRootSignature = &root;
    if (hardware) {
        static const auto kDxil = CompileRayQueries();
        desc.CS                 = {kDxil.data(), kDxil.size()};
    } else {
        const auto& code = DirectXTraceBytecode(true);
        desc.CS          = {code->GetBufferPointer(), code->GetBufferSize()};
    }
    ComPtr<ID3D12PipelineState> pipeline;
    RequireDirectX(
        device.CreateComputePipelineState(&desc, IID_PPV_ARGS(pipeline.GetAddressOf())),
        "Create path pipeline");
    return pipeline;
}

}
