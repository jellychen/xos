/**
 * @file d3d12-pipeline.h
 * @brief Root bindings and shader selection for Windows path integration.
 */

#ifndef NXR_RENDER_NERION_TRACER_BACKEND_WINDOWS_D3D12_PIPELINE_H
#define NXR_RENDER_NERION_TRACER_BACKEND_WINDOWS_D3D12_PIPELINE_H

#include <d3d12.h>
#include <wrl/client.h>

namespace XOS::Nerion::Detail {

/**
 * @brief Test hardware traversal and shader model support on one actual adapter.
 * @param device Candidate Direct3D 12 device.
 * @return True when inline ray queries and DXC are available.
 */
[[nodiscard]] bool SupportsInlineQueries(ID3D12Device& device) noexcept;

/**
 * @brief Create the compute root signature with twelve constants and four root descriptors.
 * @param device Job-local device.
 * @return Owned root signature.
 * @throws TraceException If serialization or device creation fails.
 */
[[nodiscard]] Microsoft::WRL::ComPtr<ID3D12RootSignature> CreateTraceRoot(ID3D12Device& device);

/**
 * @brief Bind a Windows HLSL kernel to the job root signature.
 * @param device Job-local device.
 * @param root Root signature shared across dispatches.
 * @param hardware Select DXR instead of threaded BVH traversal.
 * @return Owned compute pipeline.
 * @throws std::runtime_error On compiler or pipeline errors.
 */
[[nodiscard]] Microsoft::WRL::ComPtr<ID3D12PipelineState>
CreateTracePipeline(ID3D12Device& device, ID3D12RootSignature& root, bool hardware);

}

#endif
