/**
 * @file d3d12-device.cc
 * @brief Direct queue rendering, explicit resource transitions and aligned D3D12 readback.
 */

#include "d3d12-device.h"
#include "../pipeline-store.h"
#include "../../platform/d3d12-context.h"
#include "shader/solid.h"
#include "shader/filter.h"
#include "../../core/filter-plan.h"
#include "../../core/paint-packet.h"
#include "../unsupported-operation.h"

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
 * @brief Single-sample targets and PSOs use the same geometry-derived edge coverage.
 */
constexpr DXGI_SAMPLE_DESC kSamples{1, 0};

/**
 * @brief Compile a shader during pipeline initialization.
 * @tparam N Number of source bytes including the trailing null.
 * @param source Backend-local shader source.
 * @param entry HLSL entry name.
 * @param profile Shader model.
 * @return Owned bytecode.
 * @throws std::runtime_error On shader failure.
 */
template <std::size_t N>
ComPtr<ID3DBlob> Compile(const char (&source)[N], const char* entry, const char* profile) {
    ComPtr<ID3DBlob> code;
    CheckD3D12(D3DCompile(
        source,
        N - 1,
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
 * @brief Device-scoped compiled stages for single-sample BGRA targets.
 */
struct D3D12Pipelines {
    /**
     * @brief Compile the common graphics variants once per pipeline set.
     * @param gpu Native owner of the root signature and compiled shader states.
     * @throws std::runtime_error If a shader or pipeline cannot be created.
     */
    explicit D3D12Pipelines(ID3D12Device* gpu);

    /**
     * @brief Root signature shared by graphics and compute stages on this device.
     */
    ComPtr<ID3D12RootSignature> root_;

    /**
     * @brief Immutable pipeline state retained for the offscreen target.
     */
    ComPtr<ID3D12PipelineState> pipeline_;

    /**
     * @brief Unblended strips for exact replacement of selected device pixels.
     */
    ComPtr<ID3D12PipelineState> replace_;

    /**
     * @brief Explicit composition over premultiplied parent samples.
     */
    ComPtr<ID3D12PipelineState> sampled_;

    /**
     * @brief Convolution stage compiled on first use by any canvas sharing this set.
     */
    ComPtr<ID3D12PipelineState> filter_;
};

/**
 * @brief Build the strip input layout and optional pixel shader root arguments.
 * @param gpu Validated device receiving the root signature and all graphics states.
 * @throws std::runtime_error On shader or pipeline failure.
 */
D3D12Pipelines::D3D12Pipelines(ID3D12Device* gpu) {
    D3D12_ROOT_PARAMETER parameters[3]{};
    parameters[0].ParameterType            = D3D12_ROOT_PARAMETER_TYPE_SRV;
    parameters[0].ShaderVisibility         = D3D12_SHADER_VISIBILITY_PIXEL;
    parameters[1].ParameterType            = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[1].Constants.Num32BitValues = sizeof(SamplePlan) / sizeof(UINT);
    parameters[1].ShaderVisibility         = D3D12_SHADER_VISIBILITY_ALL;
    parameters[2].ParameterType            = D3D12_ROOT_PARAMETER_TYPE_UAV;
    parameters[2].ShaderVisibility         = D3D12_SHADER_VISIBILITY_ALL;
    D3D12_ROOT_SIGNATURE_DESC signature{};
    signature.NumParameters = 3;
    signature.pParameters   = parameters;
    signature.Flags         = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    ComPtr<ID3DBlob> blob;
    CheckD3D12(
        D3D12SerializeRootSignature(&signature, D3D_ROOT_SIGNATURE_VERSION_1, &blob, nullptr));
    CheckD3D12(gpu->CreateRootSignature(
        0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&root_)));

    /*
     * Use SV_VertexID for strip corners and advance the input slot once per instance.
     */
    const auto                     vertex   = Compile(kD3D12Solid, "Expand", "vs_5_0");
    const auto                     fragment = Compile(kD3D12Solid, "Shade", "ps_5_0");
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
    desc.SampleDesc               = kSamples;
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
    CheckD3D12(gpu->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pipeline_)));
    blend.BlendEnable = FALSE;
    CheckD3D12(gpu->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&replace_)));
    const auto sampled = Compile(kD3D12Solid, "SampleSource", "ps_5_0");
    desc.PS            = {sampled->GetBufferPointer(), sampled->GetBufferSize()};
    CheckD3D12(gpu->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&sampled_)));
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
     * @param states Compiled stages of the parent or null for a root target.
     * @throws std::runtime_error On native failure.
     */
    D3D12Device(
        int                             width,
        int                             height,
        const HostContext&              host,
        std::shared_ptr<D3D12Pipelines> states = {});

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
     * @brief Report support for private child targets and aligned sampling.
     * @return True for a completed graphics pipeline.
     */
    [[nodiscard]] bool SupportsLayers() const noexcept override {
        return true;
    }

    /**
     * @brief Validate the filter before issuing any commands.
     * @param effects Requested layer or image processing.
     * @return True for supported spatial filters and device blends.
     */
    [[nodiscard]] bool SupportsEffects(const LayerEffects& effects) const noexcept override {
        return effects.operation_ <= BlendOperator::HSL_LUMINOSITY;
    }

    /**
     * @brief Allocate a private child on this direct queue.
     * @param width Layer width in pixels.
     * @param height Layer height in pixels.
     * @return Isolated child retaining the same native context.
     * @throws std::runtime_error If resource creation fails.
     */
    [[nodiscard]] std::unique_ptr<Device> CreateLayer(int width, int height) override {
        HostContext host{Backend::D3D12, nullptr, context_.gpu_.Get(), context_.queue_.Get()};
        return std::make_unique<D3D12Device>(width, height, host, states_);
    }

    /**
     * @brief Submit an image, mask or child attachment with clip coverage.
     * @param mesh Borrowed instance stream.
     * @param placements Empty for an aligned image.
     * @param clear Optional initial target color.
     * @param replace Full replacement uses the separate transfer path.
     * @param source Image or child attachment and color operation.
     * @return False for a batch requiring ordinary strip expansion.
     * @throws std::runtime_error If command encoding fails.
     */
    bool SubmitMesh(
        std::span<const Instance>    mesh,
        std::span<const Placement>   placements,
        std::optional<std::uint32_t> clear,
        bool                         replace,
        const PixelSource*           source) override;

    /**
     * @brief Submit strips in painter order.
     * @param bands Borrowed until return.
     * @param clear Initial ARGB or load on absence.
     * @param replace Write source pixels directly instead of blending over the target.
     * @throws std::runtime_error On encoding failure.
     */
    void Submit(std::span<const Instance> bands, std::optional<std::uint32_t> clear, bool replace)
        override;

    /**
     * @brief Replace every target pixel directly from an input image.
     * @param image Borrowed matching premultiplied ARGB image in top-down row order.
     * @throws std::runtime_error On transfer failure.
     */
    void Write(const Picasso::Image& image) override;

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
     * @brief Draw prepared instances and submit their command list.
     * @param bytes Vertex data length in bytes.
     * @param clear Pending clear or load request.
     * @param plan Fragment constants for sampled draws, null for solids.
     * @throws std::runtime_error On submission failure.
     */
    void Draw(UINT bytes, std::optional<std::uint32_t> clear, const SamplePlan* plan = nullptr);

    /**
     * @brief Grow shared vertex and image upload storage after the preceding fence.
     * @param bytes Required buffer size in bytes.
     * @throws std::runtime_error On resource allocation failure.
     */
    void Reserve(UINT64 bytes);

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
     * @brief Retain the root signature and all states until the command list retires.
     */
    std::shared_ptr<D3D12Pipelines> states_;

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
     * @brief Reusable symmetric convolution coefficients.
     */
    GaussianWeights weights_;

    /**
     * @brief Host staging for the current submission's direct-axis tables.
     */
    std::vector<unsigned> tables_;

    /**
     * @brief Fenced GPU-only source and destination staging for the pixel shader.
     */
    ComPtr<ID3D12Resource> samples_;

    /**
     * @brief Keep a copied child alive until this command list retires.
     */
    ComPtr<ID3D12Resource> input_;

    /**
     * @brief Descriptor heap holding the single render target view.
     */
    ComPtr<ID3D12DescriptorHeap> heap_;

    /**
     * @brief Persistent single-sample render target retained between draws.
     */
    ComPtr<ID3D12Resource> color_;

    /**
     * @brief Shared vertex and texture staging resource retained through GPU completion.
     */
    ComPtr<ID3D12Resource> upload_;

    /**
     * @brief Reusable readback backing for the immutable texture footprint.
     */
    ComPtr<ID3D12Resource> readback_;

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
 * @param states Shared stages of the parent layer on this device.
 * @throws std::runtime_error On invalid queue or resource failure.
 */
D3D12Device::D3D12Device(
    int                             width,
    int                             height,
    const HostContext&              host,
    std::shared_ptr<D3D12Pipelines> states)
    : context_(host), states_(std::move(states)) {
    /*
     * The draw surface stays in render-target state between submissions.
     */
    texture_.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    texture_.Width            = width;
    texture_.Height           = height;
    texture_.DepthOrArraySize = 1;
    texture_.MipLevels        = 1;
    texture_.Format           = kFormat;
    texture_.SampleDesc       = kSamples;
    texture_.Flags            = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    color_ = Allocate(texture_, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_RENDER_TARGET);
    const D3D12_DESCRIPTOR_HEAP_DESC heap{
        D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
    CheckD3D12(context_.gpu_->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&heap_)));
    context_.gpu_->CreateRenderTargetView(
        color_.Get(), nullptr, heap_->GetCPUDescriptorHandleForHeapStart());
    if (!states_) {
        states_ =
            PipelineStore::Acquire<D3D12Pipelines>(host, Backend::D3D12, context_.gpu_.Get(), [&] {
                return std::make_shared<D3D12Pipelines>(context_.gpu_.Get());
            });
    }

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
        states_->pipeline_.Get(),
        IID_PPV_ARGS(&list_)));
    CheckD3D12(list_->Close());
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
    input_.Reset();
}

/**
 * @brief Recycle the allocator after GPU completion.
 * @throws std::runtime_error On reset failure.
 */
void D3D12Device::Begin() {
    Wait();
    CheckD3D12(allocator_->Reset());
    CheckD3D12(list_->Reset(allocator_.Get(), states_->pipeline_.Get()));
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
 * @brief Share the fenced upload heap across image replacements and vertex streams.
 * @param bytes Minimum capacity of the resource.
 * @throws std::runtime_error If the upload heap cannot be allocated.
 */
void D3D12Device::Reserve(UINT64 bytes) {
    if (!upload_ || upload_->GetDesc().Width < bytes) {
        upload_ =
            Allocate(Buffer(bytes), D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
    }
}

/**
 * @brief Replace the complete BGRA render target using the adapter's copy layout.
 * @param image Top-down premultiplied pixels matching the target size.
 * @throws std::runtime_error On synchronization, mapping or submission failure.
 */
void D3D12Device::Write(const Picasso::Image& image) {
    /*
     * Begin retires any vertex references before the upload is reused. The
     * footprint may end at the final visible byte rather than the full pitch.
     */
    Begin();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64                             bytes = 0;
    context_.gpu_->GetCopyableFootprints(&texture_, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
    Reserve(bytes);
    void*             data = nullptr;
    const D3D12_RANGE empty{};
    CheckD3D12(upload_->Map(0, &empty, &data));
    for (int y = 0; y < image.Height(); ++y) {
        const auto row = image.Row(y);
        std::memcpy(
            static_cast<std::byte*>(data) + footprint.Offset +
                std::size_t(y) * footprint.Footprint.RowPitch,
            row.data(),
            row.size_bytes());
    }
    upload_->Unmap(0, nullptr);

    /*
     * Restore the state expected by subsequent incremental drawing and readback.
     */
    D3D12_TEXTURE_COPY_LOCATION from{};
    from.pResource       = upload_.Get();
    from.Type            = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    from.PlacedFootprint = footprint;
    D3D12_TEXTURE_COPY_LOCATION to{};
    to.pResource = color_.Get();
    to.Type      = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    Transition(color_.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_DEST);
    list_->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    Transition(color_.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_RENDER_TARGET);
    Commit();
}

/**
 * @brief Bind the target and stream instances once per pass.
 * @param bands Ordered strips.
 * @param clear Optional replacement ARGB.
 * @param replace Write source pixels directly instead of blending over the target.
 * @throws std::runtime_error On device failure.
 */
void D3D12Device::Submit(
    std::span<const Instance>    bands,
    std::optional<std::uint32_t> clear,
    bool                         replace) {
    Begin();
    if (replace) {
        list_->SetPipelineState(states_->replace_.Get());
    }
    if (!bands.empty()) {
        /*
         * The prior fence protects CPU writes to the persistent upload allocation.
         */
        Reserve(std::bit_ceil(bands.size_bytes()));
        void*             data = nullptr;
        const D3D12_RANGE empty{};
        CheckD3D12(upload_->Map(0, &empty, &data));
        std::memcpy(data, bands.data(), bands.size_bytes());
        upload_->Unmap(0, nullptr);
    }
    Draw(UINT(bands.size_bytes()), clear);
}

/**
 * @brief Transfer both sample planes before issuing a single unblended draw.
 * @param mesh Source coverage in device coordinates.
 * @param placements Empty for a sampled draw.
 * @param clear Initial color or load the target.
 * @param replace Whole-target replacement uses Write.
 * @param source Borrowed source and resolved filter.
 * @return True if the sampled draw was submitted.
 * @throws std::runtime_error If staging or submission fails.
 */
bool D3D12Device::SubmitMesh(
    std::span<const Instance>    mesh,
    std::span<const Placement>   placements,
    std::optional<std::uint32_t> clear,
    bool                         replace,
    const PixelSource*           source) {
    if (!source || !placements.empty() || mesh.empty() || replace) {
        return false;
    }
    PaintPacket packet(*source, UINT(texture_.Width), texture_.Height);

    /*
     * Device textures use the driver's padded footprints. Host images are
     * copied as tight native words to avoid padding every source row.
     */
    const auto*                        child = static_cast<const D3D12Device*>(source->attachment_);
    const auto&                        image = source->image_;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT front{}, back{};
    constexpr UINT64                   kMask      = D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT - 1;
    const UINT64                       hostBytes  = source->paint_ ? UINT64(packet.Words()) * 4
                                                    : child        ? 0
                                                            : UINT64(image.Width()) * image.Height() * 4;
    UINT64                             frontBytes = hostBytes;
    if (child) {
        UINT64 textureBytes = 0;
        context_.gpu_->GetCopyableFootprints(
            &child->texture_, 0, 1, 0, &front, nullptr, nullptr, &textureBytes);
        front.Offset = (hostBytes + kMask) & ~kMask;
        frontBytes   = front.Offset + textureBytes;
        if (source->paint_) {
            packet.SetAttachmentOffset(UINT(front.Offset / 4));
        }
    }
    const auto offset = (frontBytes + kMask) & ~kMask;
    const auto area   = SamplePlan::Capture(*source, int(texture_.Width), int(texture_.Height));
    if (area.IsEmpty()) {
        return false;
    }
    const D3D12_BOX box{
        UINT(area.left_), UINT(area.top_), 0, UINT(area.right_), UINT(area.bottom_), 1};
    UINT64 backBytes = 0;
    if (!clear) {
        auto region   = texture_;
        region.Width  = box.right - box.left;
        region.Height = box.bottom - box.top;
        context_.gpu_->GetCopyableFootprints(&region, 0, 1, 0, &back, nullptr, nullptr, &backBytes);
        back.Offset = offset;
    }
    const auto base = std::max<UINT64>(4, offset + backBytes);
    if (base > UINT32_MAX || mesh.size_bytes() > UINT32_MAX) {
        throw UnsupportedOperation("D3D12 sampled draw exceeds raw buffer range");
    }
    SamplePlan plan(
        *source,
        mesh.front().color_,
        clear,
        child ? front.Footprint.RowPitch / 4 : unsigned(image.Width()),
        back.Footprint.RowPitch / 4,
        UINT(offset / 4));
    if (source->layer_ && source->layer_->shadow_color_) {
        /*
         * The original shadow foreground retains its padded row pitch even
         * after the filtered alpha plane switches to tightly packed rows.
         */
        plan.draw_[0] = (plan.draw_[0] & 0xff000000u) | plan.rows_[0];
    }
    const FilterPlan filters(plan, source->layer_, base, UINT(texture_.Width), texture_.Height);
    const auto       bytes = filters.Bytes();
    if (!filters.Passes().empty() && !states_->filter_) {
        const auto                        shader = Compile(kD3D12Filter, "Filter", "cs_5_0");
        D3D12_COMPUTE_PIPELINE_STATE_DESC desc{};
        desc.pRootSignature = states_->root_.Get();
        desc.CS             = {shader->GetBufferPointer(), shader->GetBufferSize()};
        CheckD3D12(
            context_.gpu_->CreateComputePipelineState(&desc, IID_PPV_ARGS(&states_->filter_)));
    }
    filters.Pack(weights_, tables_);
    Begin();
    if (!samples_ || samples_->GetDesc().Width < bytes) {
        auto storage  = Buffer(bytes);
        storage.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        samples_ =
            Allocate(storage, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }
    const auto tableOffset = mesh.size_bytes() + hostBytes;
    Reserve(tableOffset + filters.TableBytes());
    const D3D12_RANGE empty{};
    void*             data = nullptr;
    CheckD3D12(upload_->Map(0, &empty, &data));
    std::memcpy(data, mesh.data(), mesh.size_bytes());
    if (source->paint_) {
        packet.Upload(*source, static_cast<std::byte*>(data) + mesh.size_bytes());
    } else if (!child) {
        SamplePlan::Upload(image, static_cast<std::byte*>(data) + mesh.size_bytes());
    }
    if (filters.TableBytes()) {
        std::memcpy(
            static_cast<std::byte*>(data) + tableOffset, tables_.data(), filters.TableBytes());
    }
    upload_->Unmap(0, nullptr);

    Transition(
        samples_.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
    /**
     * @brief Snapshot one render target and restore its state for subsequent draws.
     * @param texture Native BGRA target from the same direct queue.
     * @param footprint Driver-defined pitch and aligned buffer location.
     * @param bounds Visible texture rectangle, null for the complete source.
     */
    const auto capture = [&](ID3D12Resource*                    texture,
                             D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint,
                             const D3D12_BOX*                   bounds) {
        D3D12_TEXTURE_COPY_LOCATION from{}, to{};
        from.pResource     = texture;
        from.Type          = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        to.pResource       = samples_.Get();
        to.Type            = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        to.PlacedFootprint = footprint;
        Transition(texture, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
        list_->CopyTextureRegion(&to, 0, 0, 0, &from, bounds);
        Transition(texture, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    };
    if (child) {
        input_ = child->color_;
        capture(input_.Get(), front, nullptr);
    }
    if (hostBytes) {
        list_->CopyBufferRegion(samples_.Get(), 0, upload_.Get(), mesh.size_bytes(), hostBytes);
    }
    if (!clear) {
        capture(color_.Get(), back, &box);
    }
    if (filters.TableBytes()) {
        list_->CopyBufferRegion(
            samples_.Get(),
            bytes - filters.TableBytes(),
            upload_.Get(),
            tableOffset,
            filters.TableBytes());
    }
    auto state = D3D12_RESOURCE_STATE_COPY_DEST;
    if (!filters.Passes().empty()) {
        Transition(samples_.Get(), state, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        list_->SetPipelineState(states_->filter_.Get());
        list_->SetComputeRootSignature(states_->root_.Get());
        list_->SetComputeRootUnorderedAccessView(2, samples_->GetGPUVirtualAddress());
        for (const auto& pass : filters.Passes()) {
            list_->SetComputeRoot32BitConstants(1, sizeof(pass) / sizeof(UINT), &pass, 0);
            list_->Dispatch((pass.output_[2] + 7) / 8, (pass.output_[3] + 7) / 8, 1);
            if (&pass != &filters.Passes().back()) {
                /*
                 * A later dispatch reads this result and may reuse a plane
                 * consumed by this pass. The final transition orders the draw.
                 */
                D3D12_RESOURCE_BARRIER barrier{};
                barrier.Type          = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                barrier.UAV.pResource = samples_.Get();
                list_->ResourceBarrier(1, &barrier);
            }
        }
    }
    Transition(samples_.Get(), state, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    list_->SetPipelineState(states_->sampled_.Get());
    Draw(UINT(mesh.size_bytes()), clear, &plan);
    return true;
}

/**
 * @brief Bind the private target, optional sample constants and uploaded strip stream.
 * @param bytes Visible geometry length in bytes.
 * @param clear Pending clear, absent for a load.
 * @param plan Resolved sampled draw or null for a solid pass.
 * @throws std::runtime_error On queue failure.
 */
void D3D12Device::Draw(UINT bytes, std::optional<std::uint32_t> clear, const SamplePlan* plan) {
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
    if (bytes) {
        /*
         * Every draw spans the whole target. Geometry already contains the effective clip.
         */
        const D3D12_VIEWPORT viewport{0, 0, float(texture_.Width), float(texture_.Height), 0, 1};
        const D3D12_RECT     scissor{0, 0, LONG(texture_.Width), LONG(texture_.Height)};
        const D3D12_VERTEX_BUFFER_VIEW view{
            upload_->GetGPUVirtualAddress(), bytes, sizeof(Instance)};
        list_->RSSetViewports(1, &viewport);
        list_->RSSetScissorRects(1, &scissor);
        list_->SetGraphicsRootSignature(states_->root_.Get());
        if (plan) {
            list_->SetGraphicsRootShaderResourceView(0, samples_->GetGPUVirtualAddress());
            list_->SetGraphicsRoot32BitConstants(1, sizeof(*plan) / sizeof(UINT), plan, 0);
        }
        list_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        list_->IASetVertexBuffers(0, 1, &view);
        list_->DrawInstanced(4, UINT(bytes / sizeof(Instance)), 0, 0);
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
    if (!readback_) {
        readback_ =
            Allocate(Buffer(bytes), D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
    }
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
    to.pResource       = readback_.Get();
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
    CheckD3D12(readback_->Map(0, nullptr, &data));
    for (int y = 0; y < image.Height(); ++y) {
        std::memcpy(
            image.Row(y).data(),
            static_cast<const std::byte*>(data) + std::size_t(y) * footprint.Footprint.RowPitch,
            image.Width() * 4);
    }
    const D3D12_RANGE empty{};
    readback_->Unmap(0, &empty);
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
