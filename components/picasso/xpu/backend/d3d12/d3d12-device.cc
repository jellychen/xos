/**
 * @file d3d12-device.cc
 * @brief Direct queue rendering, explicit resource transitions and aligned D3D12 readback.
 */

#include "d3d12-device.h"
#include "../../platform/d3d12-context.h"
#include "shader/solid.h"

#include <bit>
#include <cstring>
#include <stdexcept>
#include <string>

#include <windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

namespace XOS::Picasso::Xpu::Detail {

namespace {

using Microsoft::WRL::ComPtr;

/**
 * @brief BGRA bytes map to native little-endian ARGB words.
 */
constexpr auto kFormat = DXGI_FORMAT_B8G8R8A8_UNORM;

/**
 * @brief Compile a shader during pipeline initialization.
 * @param entry HLSL entry name.
 * @param profile Shader model.
 * @return Owned bytecode.
 * @throws std::runtime_error On shader failure.
 */
ComPtr<ID3DBlob> Compile(const char* entry, const char* profile) {
    ComPtr<ID3DBlob> code;
    CheckD3D12(D3DCompile(
        kD3D12Solid,
        sizeof(kD3D12Solid) - 1,
        nullptr,
        nullptr,
        nullptr,
        entry,
        profile,
        D3DCOMPILE_OPTIMIZATION_LEVEL3,
        0,
        &code,
        nullptr));
    return code;
}

/**
 * @brief Own private resources and retain the host device and direct queue when supplied.
 */
class D3D12Device final : public Device {
public:

    /**
     * @brief Allocate a private BGRA target and command list.
     * @param width Target width.
     * @param height Target height.
     * @param host Optional matching queue and device.
     * @throws std::runtime_error On native failure.
     */
    D3D12Device(int width, int height, const HostContext& host);

    /**
     * @brief Wait for private queue work before releasing COM references.
     */
    ~D3D12Device() override {
        if (fence_->GetCompletedValue() < serial_) {
            fence_->SetEventOnCompletion(serial_, nullptr);
        }
    }

    /**
     * @brief Identify the native API.
     * @return Resolved backend.
     */
    [[nodiscard]] Backend GetBackend() const noexcept override {
        return Backend::D3D12;
    }

    /**
     * @brief Submit strips in painter order.
     * @param bands Borrowed until return.
     * @param clear Initial ARGB or load on absence.
     * @throws std::runtime_error On encoding failure.
     */
    void Submit(std::span<const Instance> bands, std::optional<std::uint32_t> clear) override;

    /**
     * @brief Synchronize previous submissions.
     * @throws std::runtime_error On device failure.
     */
    void Wait() override;

    /**
     * @brief Copy completed pixels into host memory.
     * @param image Matching top-down destination.
     * @throws std::runtime_error On readback failure.
     */
    void Read(Picasso::Image& image) override;

private:

    /**
     * @brief Create the root signature and fixed pipeline.
     * @throws std::runtime_error On pipeline failure.
     */
    void Prepare();

    /**
     * @brief Allocate a committed resource.
     * @param description Texture or buffer layout.
     * @param heap CPU access type.
     * @param state Initial GPU usage.
     * @return Owned committed resource.
     * @throws std::runtime_error On allocation failure.
     */
    [[nodiscard]] ComPtr<ID3D12Resource> Allocate(
        const D3D12_RESOURCE_DESC& description,
        D3D12_HEAP_TYPE            heap,
        D3D12_RESOURCE_STATES      state);

    /**
     * @brief Reset only after the prior command stream has retired.
     * @throws std::runtime_error On device failure.
     */
    void Begin();

    /**
     * @brief Execute commands and signal the private fence.
     * @throws std::runtime_error On driver failure.
     */
    void Commit();

    /**
     * @brief Transition the sole color subresource.
     * @param resource Borrowed texture.
     * @param before Current state.
     * @param after Next usage.
     */
    void
    Transition(ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after);

    /**
     * @brief Retain native handles until all dependent resources have been destroyed.
     */
    D3D12Context context_;

    /**
     * @brief Private completion fence protecting command and upload reuse.
     */
    ComPtr<ID3D12Fence> fence_;

    /**
     * @brief Most recent value signaled on the private fence.
     */
    UINT64 serial_ = 0;

    /**
     * @brief Direct command allocator reset after the previous batch completes.
     */
    ComPtr<ID3D12CommandAllocator> allocator_;

    /**
     * @brief Reusable direct command list submitted to the graphics queue.
     */
    ComPtr<ID3D12GraphicsCommandList> list_;

    /**
     * @brief Root signature shared by all batches on this surface.
     */
    ComPtr<ID3D12RootSignature> root_;

    /**
     * @brief Immutable pipeline state retained for the offscreen target.
     */
    ComPtr<ID3D12PipelineState> pipeline_;

    /**
     * @brief Descriptor heap holding the single render target view.
     */
    ComPtr<ID3D12DescriptorHeap> heap_;

    /**
     * @brief Persistent single-sample render target retained between draws.
     */
    ComPtr<ID3D12Resource> color_;

    /**
     * @brief Vertex staging resource kept alive through GPU completion.
     */
    ComPtr<ID3D12Resource> upload_;

    /**
     * @brief Color resource description used to compute readback footprints.
     */
    D3D12_RESOURCE_DESC texture_{};
};

/**
 * @brief Describe a linear CPU staging resource.
 * @param bytes Allocation size.
 * @return Row-major buffer description.
 */
D3D12_RESOURCE_DESC Buffer(UINT64 bytes) {
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width            = bytes;
    desc.Height           = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels        = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return desc;
}

/**
 * @brief Place the resource on one adapter node.
 * @param description Native layout.
 * @param heap CPU access class.
 * @param state First permitted use.
 * @return Owned resource.
 * @throws std::runtime_error On allocation failure.
 */
ComPtr<ID3D12Resource> D3D12Device::Allocate(
    const D3D12_RESOURCE_DESC& description,
    D3D12_HEAP_TYPE            heap,
    D3D12_RESOURCE_STATES      state) {
    D3D12_HEAP_PROPERTIES properties{};
    properties.Type             = heap;
    properties.CreationNodeMask = properties.VisibleNodeMask = 1;
    ComPtr<ID3D12Resource> resource;
    CheckD3D12(context_.gpu_->CreateCommittedResource(
        &properties, D3D12_HEAP_FLAG_NONE, &description, state, nullptr, IID_PPV_ARGS(&resource)));
    return resource;
}

/**
 * @brief Retain native objects or create a default direct queue.
 * @param width Pixel width.
 * @param height Pixel height.
 * @param host Optional external handles.
 * @throws std::runtime_error On invalid queue or resource failure.
 */
D3D12Device::D3D12Device(int width, int height, const HostContext& host) : context_(host) {
    /*
     * The draw surface stays in render-target state between submissions.
     */
    texture_.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    texture_.Width            = width;
    texture_.Height           = height;
    texture_.DepthOrArraySize = 1;
    texture_.MipLevels        = 1;
    texture_.Format           = kFormat;
    texture_.SampleDesc.Count = 1;
    texture_.Flags            = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    color_ = Allocate(texture_, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_RENDER_TARGET);
    const D3D12_DESCRIPTOR_HEAP_DESC heap{
        D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
    CheckD3D12(context_.gpu_->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&heap_)));
    context_.gpu_->CreateRenderTargetView(
        color_.Get(), nullptr, heap_->GetCPUDescriptorHandleForHeapStart());
    Prepare();

    /*
     * Start closed so every pass follows the same allocator reset sequence.
     */
    CheckD3D12(context_.gpu_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)));
    CheckD3D12(context_.gpu_->CreateCommandAllocator(
        D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator_)));
    CheckD3D12(context_.gpu_->CreateCommandList(
        0,
        D3D12_COMMAND_LIST_TYPE_DIRECT,
        allocator_.Get(),
        pipeline_.Get(),
        IID_PPV_ARGS(&list_)));
    CheckD3D12(list_->Close());
}

/**
 * @brief Build an empty root signature and per-instance input layout.
 * @throws std::runtime_error On shader or pipeline failure.
 */
void D3D12Device::Prepare() {
    D3D12_ROOT_SIGNATURE_DESC signature{};
    signature.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    ComPtr<ID3DBlob> blob;
    CheckD3D12(
        D3D12SerializeRootSignature(&signature, D3D_ROOT_SIGNATURE_VERSION_1, &blob, nullptr));
    CheckD3D12(context_.gpu_->CreateRootSignature(
        0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&root_)));

    /*
     * Use SV_VertexID for strip corners and advance the input slot once per instance.
     */
    const auto                     vertex   = Compile("Expand", "vs_5_0");
    const auto                     fragment = Compile("Shade", "ps_5_0");
    constexpr auto                 kStep    = D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA;
    const D3D12_INPUT_ELEMENT_DESC inputs[] = {
        {"XCOORD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0,  0, kStep, 1},
        {"YCOORD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, kStep, 1},
        {  "DATA", 0,        DXGI_FORMAT_R32G32_UINT, 0, 32, kStep, 1}
    };
    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
    desc.pRootSignature           = root_.Get();
    desc.VS                       = {vertex->GetBufferPointer(), vertex->GetBufferSize()};
    desc.PS                       = {fragment->GetBufferPointer(), fragment->GetBufferSize()};
    desc.InputLayout              = {inputs, 3};
    desc.PrimitiveTopologyType    = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    desc.SampleMask               = UINT_MAX;
    desc.SampleDesc               = texture_.SampleDesc;
    desc.NumRenderTargets         = 1;
    desc.RTVFormats[0]            = kFormat;
    desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    desc.RasterizerState.DepthClipEnable = TRUE;

    /*
     * Premultiplied source-over applies identically to color and alpha.
     */
    auto& blend       = desc.BlendState.RenderTarget[0];
    blend.BlendEnable = TRUE;
    blend.SrcBlend = blend.SrcBlendAlpha = D3D12_BLEND_ONE;
    blend.DestBlend = blend.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    blend.BlendOp = blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    blend.RenderTargetWriteMask        = D3D12_COLOR_WRITE_ENABLE_ALL;
    CheckD3D12(context_.gpu_->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pipeline_)));
}

/**
 * @brief Use a null event to block only for the canvas fence.
 * @throws std::runtime_error On device removal.
 */
void D3D12Device::Wait() {
    if (fence_->GetCompletedValue() < serial_) {
        CheckD3D12(fence_->SetEventOnCompletion(serial_, nullptr));
    }
    CheckD3D12(context_.gpu_->GetDeviceRemovedReason());
}

/**
 * @brief Recycle the allocator after GPU completion.
 * @throws std::runtime_error On reset failure.
 */
void D3D12Device::Begin() {
    Wait();
    CheckD3D12(allocator_->Reset());
    CheckD3D12(list_->Reset(allocator_.Get(), pipeline_.Get()));
}

/**
 * @brief Submit the current list on the direct queue.
 * @throws std::runtime_error On fence or command failure.
 */
void D3D12Device::Commit() {
    CheckD3D12(list_->Close());
    ID3D12CommandList* lists[] = {list_.Get()};
    context_.queue_->ExecuteCommandLists(1, lists);
    CheckD3D12(context_.queue_->Signal(fence_.Get(), serial_ + 1));
    ++serial_;
}

/**
 * @brief Bind the target and stream instances once per pass.
 * @param bands Ordered strips.
 * @param clear Optional replacement ARGB.
 * @throws std::runtime_error On device failure.
 */
void D3D12Device::Submit(std::span<const Instance> bands, std::optional<std::uint32_t> clear) {
    Begin();
    const auto handle = heap_->GetCPUDescriptorHandleForHeapStart();
    list_->OMSetRenderTargets(1, &handle, FALSE, nullptr);
    if (clear) {
        const float channels[] = {
            ((*clear >> 16) & 255) / 255.f,
            ((*clear >> 8) & 255) / 255.f,
            (*clear & 255) / 255.f,
            (*clear >> 24) / 255.f};
        list_->ClearRenderTargetView(handle, channels, 0, nullptr);
    }
    if (!bands.empty()) {
        /*
         * The prior fence protects CPU writes to the persistent upload allocation.
         */
        if (!upload_ || upload_->GetDesc().Width < bands.size_bytes()) {
            upload_ = Allocate(
                Buffer(std::bit_ceil(bands.size_bytes())),
                D3D12_HEAP_TYPE_UPLOAD,
                D3D12_RESOURCE_STATE_GENERIC_READ);
        }
        void*             data = nullptr;
        const D3D12_RANGE empty{};
        CheckD3D12(upload_->Map(0, &empty, &data));
        std::memcpy(data, bands.data(), bands.size_bytes());
        upload_->Unmap(0, nullptr);

        /*
         * Every draw spans the whole target. Geometry already contains the effective clip.
         */
        const D3D12_VIEWPORT viewport{0, 0, float(texture_.Width), float(texture_.Height), 0, 1};
        const D3D12_RECT     scissor{0, 0, LONG(texture_.Width), LONG(texture_.Height)};
        const D3D12_VERTEX_BUFFER_VIEW view{
            upload_->GetGPUVirtualAddress(), UINT(bands.size_bytes()), sizeof(Instance)};
        list_->RSSetViewports(1, &viewport);
        list_->RSSetScissorRects(1, &scissor);
        list_->SetGraphicsRootSignature(root_.Get());
        list_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        list_->IASetVertexBuffers(0, 1, &view);
        list_->DrawInstanced(4, UINT(bands.size()), 0, 0);
    }
    Commit();
}

/**
 * @brief Transition one private texture between ordered operations.
 * @param resource Texture to transition.
 * @param before Previous state.
 * @param after Required state.
 */
void D3D12Device::Transition(
    ID3D12Resource*       resource,
    D3D12_RESOURCE_STATES before,
    D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type       = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {resource, 0, before, after};
    list_->ResourceBarrier(1, &barrier);
}

/**
 * @brief Download the target and restore its renderable state.
 * @param image Matching destination.
 * @throws std::runtime_error On copy or map failure.
 */
void D3D12Device::Read(Picasso::Image& image) {
    auto*                              source = color_.Get();
    const auto                         layout = source->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64                             bytes = 0;
    context_.gpu_->GetCopyableFootprints(&layout, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
    auto staging =
        Allocate(Buffer(bytes), D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
    Begin();

    /*
     * Restore the original state so incremental draws can follow readback.
     */
    const auto original = D3D12_RESOURCE_STATE_RENDER_TARGET;
    Transition(source, original, D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION from{};
    from.pResource = source;
    from.Type      = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    D3D12_TEXTURE_COPY_LOCATION to{};
    to.pResource       = staging.Get();
    to.Type            = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    to.PlacedFootprint = footprint;
    list_->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    Transition(source, D3D12_RESOURCE_STATE_COPY_SOURCE, original);
    Commit();
    Wait();

    /*
     * The native pitch may exceed both the logical width and Picasso row stride.
     */
    void* data = nullptr;
    CheckD3D12(staging->Map(0, nullptr, &data));
    for (int y = 0; y < image.Height(); ++y) {
        std::memcpy(
            image.Row(y).data(),
            static_cast<const std::byte*>(data) + y * footprint.Footprint.RowPitch,
            image.Width() * 4);
    }
    const D3D12_RANGE empty{};
    staging->Unmap(0, &empty);
}

}

/**
 * @brief Open a direct queue and private target.
 * @param width Pixel width.
 * @param height Pixel height.
 * @param host Optional initialized device and queue.
 * @return Owned renderer.
 * @throws std::runtime_error On device failure.
 */
std::unique_ptr<Device> MakeD3D12Device(int width, int height, const HostContext& host) {
    return std::make_unique<D3D12Device>(width, height, host);
}

}
