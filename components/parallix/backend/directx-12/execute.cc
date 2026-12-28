/**
 * @file execute.cc
 * @brief Compile HLSL and run synchronous DirectX 12 compute dispatches.
 */

#include "execute.h"

#include "../../core/device-memory.h"
#include "../../core/program-cache.h"
#include "../../core/transfer-plan.h"
#include "hlsl.h"

#include <cstring>
#include <memory>
#include <stdexcept>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

namespace XOS::Parallix::DirectX12 {

namespace {

using Microsoft::WRL::ComPtr;

/**
 * @brief Attach the failed system operation to a DirectX error.
 * @param result System status.
 * @param operation Static diagnostic label.
 * @throws std::runtime_error On a failed HRESULT.
 */
void Check(HRESULT result, const char* operation) {
    if (FAILED(result)) {
        throw std::runtime_error(
            std::string(operation) + " failed, HRESULT " + std::to_string(result));
    }
}

/**
 * @brief Keep enumeration and execution ordinals identical, excluding software adapters.
 * @return Compatible adapters in DXGI order.
 * @throws std::runtime_error For DXGI failures.
 */
std::vector<ComPtr<IDXGIAdapter1>> Adapters() {
    /*
     * Probe feature level without retaining a device on each unselected card.
     */
    ComPtr<IDXGIFactory1> factory;
    Check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "CreateDXGIFactory1");
    std::vector<ComPtr<IDXGIAdapter1>> adapters;
    for (UINT i = 0;; ++i) {
        ComPtr<IDXGIAdapter1> adapter;
        const auto            status = factory->EnumAdapters1(i, &adapter);
        if (status == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        Check(status, "EnumAdapters1");
        DXGI_ADAPTER_DESC1 desc{};
        Check(adapter->GetDesc1(&desc), "GetDesc1");
        if (!(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) &&
            SUCCEEDED(D3D12CreateDevice(
                adapter.Get(), D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), nullptr))) {
            adapters.push_back(adapter);
        }
    }
    return adapters;
}

/**
 * @brief Compile the generated compute entry point with the Windows SDK compiler.
 * @param kernel Checked program.
 * @return Owned shader bytecode.
 * @throws std::runtime_error Including the shader diagnostics on failure.
 */
ComPtr<ID3DBlob> Compile(const Kernel& kernel) {
    /*
     * Use strict arithmetic to keep the graph's explicit rounding points.
     */
    const auto       source = Generate(kernel);
    ComPtr<ID3DBlob> shader, errors;
    const auto       status = D3DCompile(
        source.data(),
        source.size(),
        "parallix.hlsl",
        nullptr,
        nullptr,
        "compute_main",
        "cs_5_1",
        D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_IEEE_STRICTNESS,
        0,
        &shader,
        &errors);
    if (FAILED(status) && errors) {
        throw std::runtime_error(
            std::string(
                static_cast<const char*>(errors->GetBufferPointer()), errors->GetBufferSize()));
    }
    Check(status, "D3DCompile");
    return shader;
}

/**
 * @brief Match each structured buffer to its generated t or u register.
 * @param device Selected execution device.
 * @param slots Ordered arrays and final argument table.
 * @return Root signature holding two DWORDs per buffer address.
 * @throws std::runtime_error For serialization or device errors.
 */
ComPtr<ID3D12RootSignature> Signature(ID3D12Device& device, std::span<const Detail::Slot> slots) {
    /*
     * Buffer slot numbers are shared across both register classes.
     */
    std::vector<D3D12_ROOT_PARAMETER> params(slots.size());
    for (UINT i = 0; i < slots.size(); ++i) {
        params[i].ParameterType =
            slots[i].writable_ ? D3D12_ROOT_PARAMETER_TYPE_UAV : D3D12_ROOT_PARAMETER_TYPE_SRV;
        params[i].Descriptor.ShaderRegister = i;
        params[i].ShaderVisibility          = D3D12_SHADER_VISIBILITY_ALL;
    }
    D3D12_ROOT_SIGNATURE_DESC desc{};
    desc.NumParameters = static_cast<UINT>(params.size());
    desc.pParameters   = params.data();
    ComPtr<ID3DBlob> bytes;
    Check(
        D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &bytes, nullptr),
        "Serialize root signature");
    ComPtr<ID3D12RootSignature> signature;
    Check(
        device.CreateRootSignature(
            0, bytes->GetBufferPointer(), bytes->GetBufferSize(), IID_PPV_ARGS(&signature)),
        "CreateRootSignature");
    return signature;
}

/**
 * @brief Allocate a single structured buffer or staging range.
 * @param device Selected execution device.
 * @param size Active byte count.
 * @param type Heap determining CPU accessibility and initial usage.
 * @param persistent Start a device buffer in the shared inter-submission state.
 * @return Owned committed resource.
 * @throws std::runtime_error For device allocation failure.
 */
ComPtr<ID3D12Resource>
Allocate(ID3D12Device& device, UINT64 size, D3D12_HEAP_TYPE type, bool persistent = false) {
    /*
     * Default buffers can change between SRV and UAV roles across passes.
     */
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type             = type;
    heap.CreationNodeMask = 1;
    heap.VisibleNodeMask  = 1;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width            = size;
    desc.Height           = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels        = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (type == D3D12_HEAP_TYPE_DEFAULT) {
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    }
    const auto state = persistent                       ? D3D12_RESOURCE_STATE_COMMON
                       : type == D3D12_HEAP_TYPE_UPLOAD ? D3D12_RESOURCE_STATE_GENERIC_READ
                                                        : D3D12_RESOURCE_STATE_COPY_DEST;
    ComPtr<ID3D12Resource> resource;
    Check(
        device.CreateCommittedResource(
            &heap, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr, IID_PPV_ARGS(&resource)),
        "CreateCommittedResource");
    return resource;
}

/**
 * @brief Order copies and kernel access to a writable array.
 * @param list Active command list.
 * @param resource Device-local buffer.
 * @param before Current resource state.
 * @param after Next operation's required state.
 */
void Transition(
    ID3D12GraphicsCommandList& list,
    ID3D12Resource*            resource,
    D3D12_RESOURCE_STATES      before,
    D3D12_RESOURCE_STATES      after) {
    /*
     * One buffer occupies a single subresource.
     */
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource   = resource;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter  = after;
    list.ResourceBarrier(1, &barrier);
}

/**
 * @brief Transfer one explicit array through a staging buffer on its owning queue.
 * @param device Owner of the storage.
 * @param queue Ordered compute queue shared with the array's consumers.
 * @param buffer Persistent resource initially in the common state.
 * @param source Host bytes for upload, empty for download.
 * @param target Host bytes for download, empty for upload.
 * @throws std::runtime_error On allocation, mapping, submission or device failure.
 */
void Transfer(
    ID3D12Device&          device,
    ID3D12CommandQueue&    queue,
    ID3D12Resource&        buffer,
    std::span<const float> source,
    std::span<float>       target) {
    /*
     * No temporary upload or readback heap survives an explicit transfer.
     * Native kernel dispatches bind the default-heap resource directly.
     */
    const bool upload = !source.empty();
    const auto size   = upload ? source.size_bytes() : target.size_bytes();
    auto stage = Allocate(device, size, upload ? D3D12_HEAP_TYPE_UPLOAD : D3D12_HEAP_TYPE_READBACK);
    const D3D12_RANGE empty{};
    if (upload) {
        void* data = nullptr;
        Check(stage->Map(0, &empty, &data), "Map resident upload");
        std::memcpy(data, source.data(), size);
        stage->Unmap(0, nullptr);
    }

    /*
     * Restore COMMON before handing the buffer to another command list.
     */
    constexpr auto                    kType = D3D12_COMMAND_LIST_TYPE_COMPUTE;
    ComPtr<ID3D12CommandAllocator>    allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    Check(device.CreateCommandAllocator(kType, IID_PPV_ARGS(&allocator)), "CreateCommandAllocator");
    Check(
        device.CreateCommandList(0, kType, allocator.Get(), nullptr, IID_PPV_ARGS(&list)),
        "CreateCommandList");
    const auto state = upload ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_COPY_SOURCE;
    Transition(*list.Get(), &buffer, D3D12_RESOURCE_STATE_COMMON, state);
    if (upload) {
        list->CopyBufferRegion(&buffer, 0, stage.Get(), 0, size);
    } else {
        list->CopyBufferRegion(stage.Get(), 0, &buffer, 0, size);
    }
    Transition(*list.Get(), &buffer, state, D3D12_RESOURCE_STATE_COMMON);
    Check(list->Close(), "Close transfer");

    /*
     * Host pointers are borrowed only until the explicit transfer returns.
     */
    ComPtr<ID3D12Fence> fence;
    Check(device.CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "CreateFence");
    ID3D12CommandList* commands[] = {list.Get()};
    queue.ExecuteCommandLists(1, commands);
    Check(queue.Signal(fence.Get(), 1), "Signal transfer");
    Check(fence->SetEventOnCompletion(1, nullptr), "Wait for transfer");
    Check(device.GetDeviceRemovedReason(), "DirectX 12 transfer");
    if (!upload) {
        void* data = nullptr;
        Check(stage->Map(0, nullptr, &data), "Map resident readback");
        std::memcpy(target.data(), data, size);
        stage->Unmap(0, &empty);
    }
}

/**
 * @brief Retain every in-flight allocation until the launch fence completes.
 */
struct Binding {
    /**
     * @brief Optional staging allocation for initial data.
     */
    ComPtr<ID3D12Resource> upload_;

    /**
     * @brief Device storage shared by all passes.
     */
    ComPtr<ID3D12Resource> output_;

    /**
     * @brief Host-visible destination for writable results.
     */
    ComPtr<ID3D12Resource> readback_;

    /**
     * @brief Last state recorded into the current command list.
     */
    D3D12_RESOURCE_STATES state_ = D3D12_RESOURCE_STATE_COPY_DEST;
};

/**
 * @brief Record one binding and any necessary initial transfer.
 * @param device Selected execution device.
 * @param list Active command list.
 * @param storage Borrowed host range.
 * @return Allocations retained until completion.
 * @throws std::runtime_error For allocation or mapping errors.
 */
Binding
Bind(ID3D12Device& device, ID3D12GraphicsCommandList& list, const Detail::Storage& storage) {
    /*
     * A scratch range overwritten in full needs only device-local storage.
     */
    Binding binding;
    if (storage.memory_) {
        binding.output_ = *static_cast<ComPtr<ID3D12Resource>*>(storage.memory_->resource_.get());
        binding.state_  = D3D12_RESOURCE_STATE_COMMON;
        return binding;
    }
    const auto size = storage.bytes_.size();
    binding.output_ = Allocate(device, size, D3D12_HEAP_TYPE_DEFAULT);
    if (storage.upload_) {
        binding.upload_ = Allocate(device, size, D3D12_HEAP_TYPE_UPLOAD);
        const D3D12_RANGE empty{};
        void*             destination = nullptr;
        Check(binding.upload_->Map(0, &empty, &destination), "Map upload");
        std::memcpy(destination, storage.bytes_.data(), size);
        binding.upload_->Unmap(0, nullptr);
        list.CopyBufferRegion(binding.output_.Get(), 0, binding.upload_.Get(), 0, size);
    }
    if (storage.writable_) {
        binding.readback_ = Allocate(device, size, D3D12_HEAP_TYPE_READBACK);
    }
    return binding;
}

/**
 * @brief Share root signatures and pipelines only on their creating device.
 */
using Program = std::pair<ComPtr<ID3D12RootSignature>, ComPtr<ID3D12PipelineState>>;

/**
 * @brief Submit one independent command list and wait for host-visible results.
 * @param device Selected device.
 * @param queue Shared compute queue.
 * @param cache Device-local compiled program cache.
 * @param batch Checked invocations sharing a domain.
 * @param repeats Ordered iterations of all invocations.
 * @throws std::length_error For resource or workgroup limits.
 * @throws std::runtime_error For compiler or GPU failure.
 */
void Execute(
    ID3D12Device&                       device,
    ID3D12CommandQueue&                 queue,
    Detail::ProgramCache<Program>&      cache,
    std::span<const Detail::Invocation> batch,
    std::uint32_t                       repeats) {
    /*
     * Use one allocator, command list and fence per replay.
     */
    constexpr UINT64                  kMaxBytes = UINT64{1} << 29;
    const Detail::TransferPlan        plan(batch, kMaxBytes);
    constexpr auto                    kType = D3D12_COMMAND_LIST_TYPE_COMPUTE;
    ComPtr<ID3D12CommandAllocator>    allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    Check(device.CreateCommandAllocator(kType, IID_PPV_ARGS(&allocator)), "CreateCommandAllocator");
    Check(
        device.CreateCommandList(0, kType, allocator.Get(), nullptr, IID_PPV_ARGS(&list)),
        "CreateCommandList");
    std::vector<Binding> bindings;
    for (const auto& range : plan.storage_) {
        bindings.push_back(Bind(device, *list.Get(), range));
    }
    std::vector<Program> programs;
    for (std::size_t step = 0; step < batch.size(); ++step) {
        const auto& kernel   = batch[step].kernel_;
        const auto& dispatch = batch[step].dispatch_;
        const auto& slots    = plan.bindings_[step];
        const auto  groups   = kernel.BlockCount(dispatch.count_);
        if (slots.size() > 32 || groups > D3D12_CS_DISPATCH_MAX_THREAD_GROUPS_PER_DIMENSION) {
            throw std::length_error("DirectX 12 dispatch limits exceeded");
        }

        /*
         * The root signature, compiled code and pipeline describe one immutable graph.
         */
        const auto program = cache.Get(kernel, dispatch, [&](const Kernel& programKernel) {
            const auto                        signature = Signature(device, slots);
            const auto                        shader    = Compile(programKernel);
            D3D12_COMPUTE_PIPELINE_STATE_DESC desc{};
            desc.pRootSignature = signature.Get();
            desc.CS             = {shader->GetBufferPointer(), shader->GetBufferSize()};
            ComPtr<ID3D12PipelineState> pipeline;
            Check(
                device.CreateComputePipelineState(&desc, IID_PPV_ARGS(&pipeline)),
                "CreateComputePipelineState");

            return Program{signature, pipeline};
        });
        programs.push_back(program);
    }
    for (std::uint32_t iteration = 0; iteration < repeats; ++iteration) {
        for (std::size_t step = 0; step < batch.size(); ++step) {
            const auto& slots  = plan.bindings_[step];
            const auto  groups = batch[step].kernel_.BlockCount(batch[step].dispatch_.count_);
            const auto& [signature, pipeline] = programs[step];

            /*
             * Transitions order changes of access mode. Consecutive writes in
             * the same state require an explicit UAV barrier.
             */
            list->SetPipelineState(pipeline.Get());
            list->SetComputeRootSignature(signature.Get());
            for (UINT i = 0; i < slots.size(); ++i) {
                auto&      binding  = bindings[slots[i].index_];
                const auto next     = slots[i].writable_
                                          ? D3D12_RESOURCE_STATE_UNORDERED_ACCESS
                                          : D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                auto*      resource = binding.output_.Get();
                if (binding.state_ != next) {
                    Transition(*list.Get(), resource, binding.state_, next);
                    binding.state_ = next;
                } else if (slots[i].writable_) {
                    D3D12_RESOURCE_BARRIER barrier{};
                    barrier.Type          = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                    barrier.UAV.pResource = resource;
                    list->ResourceBarrier(1, &barrier);
                }
                if (slots[i].writable_) {
                    list->SetComputeRootUnorderedAccessView(i, resource->GetGPUVirtualAddress());
                } else {
                    list->SetComputeRootShaderResourceView(i, resource->GetGPUVirtualAddress());
                }
            }
            list->Dispatch(groups, 1, 1);
        }
    }
    Detail::ResidentContext* context   = nullptr;
    std::size_t              direct    = 0;
    bool                     needsHost = false;
    for (std::size_t i = 0; i < bindings.size(); ++i) {
        const auto& binding = bindings[i];
        if (const auto* memory = plan.storage_[i].memory_) {
            context = memory->owner_.get();
            ++direct;
            if (binding.state_ != D3D12_RESOURCE_STATE_COMMON) {
                Transition(
                    *list.Get(),
                    binding.output_.Get(),
                    binding.state_,
                    D3D12_RESOURCE_STATE_COMMON);
            }
        }
        if (binding.readback_) {
            needsHost = true;
            Transition(
                *list.Get(),
                binding.output_.Get(),
                binding.state_,
                D3D12_RESOURCE_STATE_COPY_SOURCE);
            list->CopyResource(binding.readback_.Get(), binding.output_.Get());
        }
    }

    /*
     * A null event makes the wait synchronous. Device removal can also signal
     * a fence, so check the device before copying any results.
     */
    Check(list->Close(), "Close command list");
    ComPtr<ID3D12Fence> fence;
    Check(device.CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "CreateFence");
    ID3D12CommandList* commands[] = {list.Get()};
    const bool         deferred   = context && !needsHost;
    if (deferred) {
        /*
         * Command lists do not own the referenced resources. Retain them,
         * their allocator and all pipeline objects through fence completion.
         */
        context->pending_.emplace_back([owner         = ComPtr<ID3D12Device>(&device),
                                        retainedQueue = ComPtr<ID3D12CommandQueue>(&queue),
                                        fence,
                                        allocator,
                                        list,
                                        bindings = std::move(bindings),
                                        programs = std::move(programs)](bool wait) {
            if (wait) {
                Check(fence->SetEventOnCompletion(1, nullptr), "Wait for resident fence");
            }
            if (fence->GetCompletedValue() < 1) {
                return false;
            }
            Check(owner->GetDeviceRemovedReason(), "DirectX 12 resident dispatch");
            return true;
        });
    }
    queue.ExecuteCommandLists(1, commands);
    const auto status = queue.Signal(fence.Get(), 1);
    if (FAILED(status) && deferred) {
        context->pending_.pop_back();
    }
    Check(status, "Signal fence");
    if (context) {
        ++context->traffic_.submissions_;
        context->traffic_.device_bindings_ += direct;
    }
    if (deferred) {
        return;
    }
    Check(fence->SetEventOnCompletion(1, nullptr), "Wait for fence");
    Check(device.GetDeviceRemovedReason(), "DirectX 12 device");
    const auto& slots = plan.storage_;
    for (std::size_t i = 0; i < slots.size(); ++i) {
        if (slots[i].writable_ && !slots[i].memory_) {
            const auto        bytes = slots[i].bytes_;
            const D3D12_RANGE empty{};
            void*             source = nullptr;
            Check(bindings[i].readback_->Map(0, nullptr, &source), "Map readback");
            std::memcpy(bytes.data(), source, bytes.size());
            bindings[i].readback_->Unmap(0, &empty);
        }
    }
}

}

/**
 * @brief Compile a compute shader without opening a GPU.
 * @param kernel Frozen program for the Windows shader compiler.
 * @return Owned DXBC bytecode.
 * @throws std::invalid_argument For unsupported graph operations.
 * @throws std::runtime_error For compilation failure.
 */
std::vector<std::uint8_t> CompileDxbc(const Kernel& kernel) {
    /*
     * Copy the bytes before releasing the compiler-owned blob.
     */
    const auto  blob  = Compile(kernel);
    const auto* bytes = static_cast<const std::uint8_t*>(blob->GetBufferPointer());
    return {bytes, bytes + blob->GetBufferSize()};
}

/**
 * @brief List DirectX 12 compute adapters.
 * @return UTF-8 device labels ordered by launch ordinal.
 * @throws std::runtime_error For DXGI or text conversion failure.
 */
std::vector<std::string> DeviceNames() {
    /*
     * Convert each adapter label with its terminating null, then discard that byte.
     */
    std::vector<std::string> names;
    for (const auto& adapter : Adapters()) {
        DXGI_ADAPTER_DESC1 desc{};
        Check(adapter->GetDesc1(&desc), "GetDesc1");
        char name[sizeof(desc.Description) * 2]{};
        if (!WideCharToMultiByte(
                CP_UTF8, 0, desc.Description, -1, name, sizeof(name), nullptr, nullptr)) {
            throw std::runtime_error("Invalid DXGI adapter label");
        }
        names.emplace_back(name);
    }
    return names;
}

/**
 * @brief Initialize the selected DirectX 12 adapter for repeated submissions.
 * @param ordinal Zero-based adapter index.
 * @return Executor retaining the device and compute queue.
 * @throws std::invalid_argument For an unavailable adapter.
 * @throws std::runtime_error For driver initialization failure.
 */
Detail::Submit Create(std::uint32_t ordinal) {
    Detail::ResidentContext resident;
    return Open(ordinal, resident);
}

/**
 * @brief Open one device with native persistent array storage.
 * @param ordinal Adapter index.
 * @param resident Array context initialized for this computer.
 * @return Executor sharing the device used for resident transfers.
 * @throws std::invalid_argument For an invalid adapter index.
 * @throws std::runtime_error On initialization failure.
 */
Detail::Submit Open(std::uint32_t ordinal, Detail::ResidentContext& resident) {
    /*
     * Retain the adapter's device and queue across synchronous launches.
     */
    const auto adapters = Adapters();
    if (ordinal >= adapters.size()) {
        throw std::invalid_argument("Invalid DirectX 12 ordinal");
    }
    ComPtr<ID3D12Device> device;
    Check(
        D3D12CreateDevice(adapters[ordinal].Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)),
        "D3D12CreateDevice");
    D3D12_COMMAND_QUEUE_DESC desc{};
    desc.Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;
    ComPtr<ID3D12CommandQueue> queue;
    Check(device->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue)), "CreateCommandQueue");
    resident.allocate_ = [device](std::size_t count, std::span<float>&) {
        if (count > (UINT64{1} << 29) / sizeof(float)) {
            throw std::invalid_argument("Resident array exceeds DirectX 12 storage limit");
        }
        return std::make_shared<ComPtr<ID3D12Resource>>(
            Allocate(*device.Get(), count * sizeof(float), D3D12_HEAP_TYPE_DEFAULT, true));
    };
    resident.write_ = [device, queue](void* raw, std::span<const float> input) {
        auto& buffer = *static_cast<ComPtr<ID3D12Resource>*>(raw);
        Transfer(*device.Get(), *queue.Get(), *buffer.Get(), input, {});
    };
    resident.read_ = [device, queue](void* raw, std::span<float> output) {
        auto& buffer = *static_cast<ComPtr<ID3D12Resource>*>(raw);
        Transfer(*device.Get(), *queue.Get(), *buffer.Get(), {}, output);
    };
    auto cache = std::make_shared<Detail::ProgramCache<Program>>();
    return
        [device, queue, cache](std::span<const Detail::Invocation> batch, std::uint32_t repeats) {
            if (!Detail::HasWork(batch, "DirectX 12")) {
                return;
            }
            Execute(*device.Get(), *queue.Get(), *cache, batch, repeats);
        };
}

/**
 * @brief Execute HLSL on a selected DirectX 12 compute queue with synchronous readback.
 * @param kernel Immutable program.
 * @param dispatch Borrowed bindings retained until synchronous completion.
 * @param ordinal Zero-based DirectX 12 adapter index.
 * @throws std::invalid_argument For invalid arguments.
 * @throws std::length_error For device limit violations.
 * @throws std::runtime_error On device or submission failure.
 */
void Run(const Kernel& kernel, const Dispatch& dispatch, std::uint32_t ordinal) {
    const Detail::Invocation launch{kernel, dispatch};
    Create(ordinal)({&launch, 1}, 1);
}

}  // namespace XOS::Parallix::DirectX12
