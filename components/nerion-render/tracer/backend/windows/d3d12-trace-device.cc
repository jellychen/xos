/**
 * @file d3d12-trace-device.cc
 * @brief Build and synchronize Direct3D 12 acceleration, path integration and readback.
 */

#include "d3d12-trace-device.h"
#include "directx-tracer.h"
#include "../../trace-exception.h"
#include "../../trace-gpu-work.h"
#include "../../trace-scene-update.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Make previous UAV writes visible to the next build or dispatch.
 * @param commands Recording command list.
 * @param resource Resource whose previous writes must complete.
 */
void OrderWrites(ID3D12GraphicsCommandList& commands, ID3D12Resource& resource) {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type          = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    barrier.UAV.pResource = &resource;
    commands.ResourceBarrier(1, &barrier);
}

/**
 * @brief Order a copy relative to shader access on the same compute queue.
 * @param commands Recording command list.
 * @param resource Complete buffer being transitioned.
 * @param before Current usage.
 * @param after Required usage.
 */
void Transition(
    ID3D12GraphicsCommandList& commands,
    ID3D12Resource&            resource,
    D3D12_RESOURCE_STATES      before,
    D3D12_RESOURCE_STATES      after) {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type       = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {&resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
    commands.ResourceBarrier(1, &barrier);
}

}

/**
 * @brief Open a hardware compute stream and initialize all immutable inputs.
 * @param primitives Ordered triangle data.
 * @param packed Packed attributes, surface parameters and illumination.
 * @param options Sampling settings for the full frame.
 * @param nodes Linear software hierarchy.
 * @param device Previously enumerated adapter.
 * @throws std::runtime_error On stale adapter identity or setup failure.
 */
D3D12TraceDevice::D3D12TraceDevice(
    std::span<const TracePrimitive> primitives,
    const TraceDeviceScene&         packed,
    const TraceOptions&             options,
    std::span<const TraceNode>      nodes,
    const TraceDeviceInfo&          device)
    : frame_{options.size_.width_, options.size_.height_, options.seed_, options.max_bounces_},
      lights_(packed.light_count_),
      features_(packed.shader_features_) {
    const auto         factory = OpenTraceDxgi();
    const auto         adapter = FindTraceDxgiAdapter(*factory.Get(), device.index_);
    DXGI_ADAPTER_DESC1 description{};
    if (!adapter || FAILED(adapter->GetDesc1(&description)) || !device.luid_ ||
        std::memcmp(&description.AdapterLuid, device.luid_->data(), sizeof(LUID)) != 0) {
        throw TraceException{TraceError::DEVICE_UNAVAILABLE, "Direct3D 12 adapter changed"};
    }
    RequireDirectX(
        D3D12CreateDevice(
            adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(device_.GetAddressOf())),
        "D3D12CreateDevice");

    /*
     * Only a compute queue is needed. A single allocator can be reused because each
     * submitted batch is fenced before timing or cancellation is observed.
     */
    D3D12_COMMAND_QUEUE_DESC queue{};
    queue.Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;
    RequireDirectX(
        device_->CreateCommandQueue(&queue, IID_PPV_ARGS(queue_.GetAddressOf())),
        "Create trace queue");
    RequireDirectX(
        device_->CreateCommandAllocator(queue.Type, IID_PPV_ARGS(allocator_.GetAddressOf())),
        "Create trace allocator");
    RequireDirectX(
        device_->CreateCommandList(
            0, queue.Type, allocator_.Get(), nullptr, IID_PPV_ARGS(commands_.GetAddressOf())),
        "Create trace list");
    RequireDirectX(commands_->Close(), "Initialize trace list");
    RequireDirectX(
        device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(fence_.GetAddressOf())),
        "Create trace fence");

    /*
     * Both variants consume identical material data. The hierarchy slot alone changes
     * from a threaded BVH buffer to a GPU acceleration structure.
     */
    const bool hardware = device.backend_ == TraceBackend::D3D12_RAY_TRACING;
    root_               = CreateTraceRoot(*device_.Get());
    pipeline_           = CreateTracePipeline(*device_.Get(), *root_.Get(), hardware);
    std::vector<std::byte> storage(PackTraceDeviceStorage(packed));
    PackTraceDeviceStorage(packed, storage);
    scene_      = Upload(storage);
    primitives_ = Upload(std::as_bytes(primitives));
    if (hardware) {
        if (primitives.size() > std::numeric_limits<UINT>::max() / 3) {
            throw TraceException{TraceError::RESOURCE_LIMIT, "Too many DXR vertices"};
        }
        size_ = UINT(primitives.size());
        if (size_ != 0) {
            BuildHierarchy(size_);
        }
    } else {
        size_      = UINT(nodes.size());
        hierarchy_ = Upload(std::as_bytes(nodes));
    }
}

/**
 * @brief Allocate a dedicated row-major buffer with the requested access mode.
 * @param bytes Minimum buffer capacity.
 * @param heap Resource memory domain.
 * @param state State required on first use.
 * @param writable Enable GPU writes for unordered access or DXR.
 * @return Resource owned by the caller.
 * @throws TraceException On invalid size or failed allocation.
 */
D3D12TraceDevice::Buffer D3D12TraceDevice::Allocate(
    UINT64                bytes,
    D3D12_HEAP_TYPE       heap,
    D3D12_RESOURCE_STATES state,
    bool                  writable) {
    D3D12_HEAP_PROPERTIES properties{};
    properties.Type             = heap;
    properties.CreationNodeMask = properties.VisibleNodeMask = 1;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width     = std::max<UINT64>(bytes, 16);
    desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1;
    desc.SampleDesc.Count                                = 1;
    desc.Layout                                          = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    desc.Flags = writable ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_NONE;
    Buffer buffer;
    RequireDirectX(
        device_->CreateCommittedResource(
            &properties,
            D3D12_HEAP_FLAG_NONE,
            &desc,
            state,
            nullptr,
            IID_PPV_ARGS(buffer.GetAddressOf())),
        "Allocate path buffer");
    return buffer;
}

/**
 * @brief Reset storage only after Finish has retired every earlier reference.
 * @throws TraceException If the command stream cannot be reset.
 */
void D3D12TraceDevice::Begin() {
    RequireDirectX(allocator_->Reset(), "Reset trace allocator");
    RequireDirectX(commands_->Reset(allocator_.Get(), nullptr), "Reset trace list");
}

/**
 * @brief Drain a submission with a synchronous null-event fence wait.
 * @throws TraceException On failed submission or device loss.
 */
void D3D12TraceDevice::Finish() {
    RequireDirectX(commands_->Close(), "Close trace list");
    ID3D12CommandList* lists[]{commands_.Get()};
    queue_->ExecuteCommandLists(1, lists);
    RequireDirectX(queue_->Signal(fence_.Get(), ++sequence_), "Signal trace fence");
    RequireDirectX(fence_->SetEventOnCompletion(sequence_, nullptr), "Wait for trace fence");
    if (fence_->GetCompletedValue() == std::numeric_limits<UINT64>::max()) {
        RequireDirectX(device_->GetDeviceRemovedReason(), "Trace device removed");
    }
}

/**
 * @brief Refresh shading data on the same queue after the preceding readback has completed.
 * @param changes Next scene, frame parameters and non-overlapping dirty intervals.
 * @throws TraceException If the upload allocation, mapping or copy fails.
 * @throws std::length_error If the replacement scene exceeds the shader address range.
 */
void D3D12TraceDevice::Update(const TraceSceneUpdate& changes) {
    const auto& scene   = changes.scene_;
    const auto& options = changes.options_;
    frame_    = {options.size_.width_, options.size_.height_, options.seed_, options.max_bounces_};
    lights_   = scene.light_count_;
    features_ = scene.shader_features_;
    if (changes.repack_) {
        /*
         * The previous frame has retired and a failed update discards this worker.
         * Release the old SRV before allocating the replacement on a crowded device.
         */
        std::vector<std::byte> storage(PackTraceDeviceStorage(scene));
        PackTraceDeviceStorage(scene, storage);
        scene_.Reset();
        scene_ = Upload(storage);
        return;
    }
    if (!changes.HasUploads()) {
        return;
    }

    /*
     * All regions share a single upload heap allocation and fence. Every source
     * is consumed before the worker can commit its new scene to the cache.
     */
    const auto  writes = changes.PackedWrites();
    std::size_t bytes{};
    for (const auto& write : writes) {
        bytes += write.data_.size();
    }

    /*
     * Camera, lighting and scalar socket edits share one committed upload page.
     * Release larger transient uploads after this copy to bound retained memory.
     */
    constexpr UINT64 kPageBytes = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
    Buffer           transient;
    auto&            staging = bytes <= kPageBytes ? edit_upload_ : transient;
    if (!staging) {
        staging = Allocate(
            std::max<UINT64>(bytes, kPageBytes),
            D3D12_HEAP_TYPE_UPLOAD,
            D3D12_RESOURCE_STATE_GENERIC_READ);
    }
    Begin();
    Transition(
        *commands_.Get(),
        *scene_.Get(),
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
        D3D12_RESOURCE_STATE_COPY_DEST);
    const D3D12_RANGE empty{};
    void*             mapped{};
    RequireDirectX(staging->Map(0, &empty, &mapped), "Map trace edits");
    std::size_t position{};
    for (const auto& [offset, data] : writes) {
        if (!data.empty()) {
            std::memcpy(static_cast<std::byte*>(mapped) + position, data.data(), data.size());
            commands_->CopyBufferRegion(scene_.Get(), offset, staging.Get(), position, data.size());
            position += data.size();
        }
    }
    const D3D12_RANGE written{0, position};
    staging->Unmap(0, &written);
    Transition(
        *commands_.Get(),
        *scene_.Get(),
        D3D12_RESOURCE_STATE_COPY_DEST,
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    Finish();
}

/**
 * @brief Copy immutable data once to local GPU memory before the first trace.
 * @param bytes Source bytes borrowed for this call.
 * @return Shader-readable buffer.
 * @throws TraceException On an oversized buffer or failed GPU transfer.
 */
D3D12TraceDevice::Buffer D3D12TraceDevice::Upload(std::span<const std::byte> bytes) {
    if (bytes.size() > std::numeric_limits<UINT>::max()) {
        throw TraceException{TraceError::RESOURCE_LIMIT, "HLSL byte offset exceeds 32 bits"};
    }
    if (bytes.empty()) {
        return Allocate(
            16, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    }

    /*
     * A zero-length read range avoids invalidating write-combined staging memory.
     */
    const auto staging =
        Allocate(bytes.size(), D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
    void*             mapped{};
    const D3D12_RANGE empty{};
    RequireDirectX(staging->Map(0, &empty, &mapped), "Map trace upload");
    std::memcpy(mapped, bytes.data(), bytes.size());
    staging->Unmap(0, nullptr);
    auto target = Allocate(bytes.size(), D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST);
    Begin();
    commands_->CopyBufferRegion(target.Get(), 0, staging.Get(), 0, bytes.size());
    Transition(
        *commands_.Get(),
        *target.Get(),
        D3D12_RESOURCE_STATE_COPY_DEST,
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    Finish();
    return target;
}

/**
 * @brief Preserve submission indices by building one non-indexed triangle geometry.
 * @param count Triangle count with three 16-byte vertices per primitive.
 * @throws TraceException On unavailable DXR interfaces, resource limits or build failure.
 */
void D3D12TraceDevice::BuildHierarchy(UINT count) {
    Microsoft::WRL::ComPtr<ID3D12Device5>              device;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> commands;
    RequireDirectX(device_.As(&device), "Query DXR device");
    RequireDirectX(commands_.As(&commands), "Query DXR list");

    /*
     * Build outputs live for the entire render. Scratch and instance inputs can retire
     * immediately after the build fence. A UAV barrier orders structure writes before reads.
     */
    const auto build = [&](const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS& inputs) {
        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO sizes{};
        device->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &sizes);
        if (!sizes.ResultDataMaxSizeInBytes) {
            throw TraceException{TraceError::RESOURCE_LIMIT, "DXR build rejected geometry"};
        }
        const auto scratch = Allocate(
            sizes.ScratchDataSizeInBytes,
            D3D12_HEAP_TYPE_DEFAULT,
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
            true);
        auto result = Allocate(
            sizes.ResultDataMaxSizeInBytes,
            D3D12_HEAP_TYPE_DEFAULT,
            D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE,
            true);
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC desc{};
        desc.Inputs                           = inputs;
        desc.ScratchAccelerationStructureData = scratch->GetGPUVirtualAddress();
        desc.DestAccelerationStructureData    = result->GetGPUVirtualAddress();
        Begin();
        commands->BuildRaytracingAccelerationStructure(&desc, 0, nullptr);
        OrderWrites(*commands.Get(), *result.Get());
        Finish();
        return result;
    };

    /*
     * Positions are already in world space after morphing and skinning.
     */
    D3D12_RAYTRACING_GEOMETRY_DESC geometry{};
    geometry.Type                   = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
    geometry.Flags                  = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
    geometry.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
    geometry.Triangles.VertexCount  = 3 * count;
    geometry.Triangles.VertexBuffer = {primitives_->GetGPUVirtualAddress(), sizeof(glm::vec4)};
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS input{};
    input.Type           = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
    input.Flags          = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
    input.DescsLayout    = D3D12_ELEMENTS_LAYOUT_ARRAY;
    input.NumDescs       = 1;
    input.pGeometryDescs = &geometry;
    bottom_              = build(input);

    /*
     * Identity placement keeps the primitive index equal to the packed material face index.
     */
    D3D12_RAYTRACING_INSTANCE_DESC instance{};
    instance.Transform[0][0] = instance.Transform[1][1] = instance.Transform[2][2] = 1;
    instance.InstanceMask                                                          = 0xff;
    instance.AccelerationStructure = bottom_->GetGPUVirtualAddress();
    const auto instances           = Upload(std::as_bytes(std::span{&instance, 1}));
    input.Type                     = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
    input.InstanceDescs            = instances->GetGPUVirtualAddress();
    hierarchy_                     = build(input);
}

/**
 * @brief Dispatch bounded sample batches and map the final sums once per tile.
 * @param pixel Full-frame origin.
 * @param extent Cropped pixel dimensions.
 * @param first Starting sample.
 * @param end One past the last sample.
 * @param sums Full-frame accumulated radiance and coverage.
 * @param work Dispatch budget and guide destination.
 * @param stop Cancellation observed after each GPU fence.
 * @throws TraceException On failed allocation, dispatch or readback.
 */
void D3D12TraceDevice::Render(
    std::size_t      pixel,
    PixelSize        extent,
    unsigned         first,
    unsigned         end,
    std::span<Color> sums,
    TraceGpuWork&    work,
    TraceStopToken   stop) {
    const auto count   = UINT(extent.width_) * extent.height_;
    const auto records = work.OutputCount(count);
    const auto bytes   = records * sizeof(glm::vec4);
    if (records > capacity_) {
        /*
         * Release both old allocations before retrying a smaller slice under memory pressure.
         */
        capacity_ = 0;
        output_.Reset();
        readback_.Reset();
        output_ =
            Allocate(bytes, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
        readback_ = Allocate(bytes, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
        capacity_ = records;
    }
    RunTraceGpuBatches(work, count, first, end, stop, [&](unsigned sample, unsigned batch) {
        /*
         * The first dispatch clears all active planes. Later dispatches read the preceding
         * sample sums. A zero traversal count prevents dereferencing an absent hierarchy.
         */
        const std::array<glm::uvec4, 3> constants{
            frame_,
            glm::uvec4{UINT(pixel), extent.width_,count,                       size_                    },
            glm::uvec4{
                       sample,         batch,
                       work.LightWord(lights_),
                       (features_ << 1u) | unsigned(sample == first)}
        };
        Begin();
        commands_->SetPipelineState(pipeline_.Get());
        commands_->SetComputeRootSignature(root_.Get());
        commands_->SetComputeRoot32BitConstants(0, 12, constants.data(), 0);
        commands_->SetComputeRootShaderResourceView(1, scene_->GetGPUVirtualAddress());
        commands_->SetComputeRootShaderResourceView(
            2, hierarchy_ ? hierarchy_->GetGPUVirtualAddress() : 0);
        commands_->SetComputeRootShaderResourceView(3, primitives_->GetGPUVirtualAddress());
        commands_->SetComputeRootUnorderedAccessView(4, output_->GetGPUVirtualAddress());
        commands_->Dispatch((count + 63) / 64, 1, 1);
        if (sample + batch == end) {
            Transition(
                *commands_.Get(),
                *output_.Get(),
                D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                D3D12_RESOURCE_STATE_COPY_SOURCE);
            commands_->CopyBufferRegion(readback_.Get(), 0, output_.Get(), 0, bytes);
            Transition(
                *commands_.Get(),
                *output_.Get(),
                D3D12_RESOURCE_STATE_COPY_SOURCE,
                D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        } else {
            OrderWrites(*commands_.Get(), *output_.Get());
        }
        Finish();
    });
    if (stop.stop_requested()) {
        return;
    }

    /*
     * Only completed slices reach the frame. Mapping never overlaps a GPU write.
     */
    const D3D12_RANGE range{0, bytes}, empty{};
    void*             address{};
    RequireDirectX(readback_->Map(0, &range, &address), "Map path sums");
    const auto* values = static_cast<const glm::vec4*>(address);
    work.AccumulateGuides(pixel, extent, frame_.x, values);
    AccumulateTraceDeviceTile(pixel, extent, frame_.x, values, sums);
    readback_->Unmap(0, &empty);
}

}
