/** D3D12 path integration. Included inside directx-tracer.cc's private namespace. */
class D3D12Path final {
    using Buffer = ComPtr<ID3D12Resource>;
    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12CommandQueue> queue_;
    ComPtr<ID3D12CommandAllocator> allocator_;
    ComPtr<ID3D12GraphicsCommandList> list_;
    ComPtr<ID3D12RootSignature> root_;
    ComPtr<ID3D12PipelineState> pipeline_;
    ComPtr<ID3D12Fence> fence_;
    UINT64 serial_{};
    std::array<Buffer, 3> inputs_;
    Buffer output_, readback_;

    Buffer Allocate(UINT64 bytes, D3D12_HEAP_TYPE type, D3D12_RESOURCE_STATES state) {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = type;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = bytes;
        desc.Height = desc.DepthOrArraySize = desc.MipLevels = desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (state == D3D12_RESOURCE_STATE_UNORDERED_ACCESS) {
            desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        }
        Buffer result;
        RequireDirectX(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
            state, nullptr, IID_PPV_ARGS(&result)), "Allocate D3D12 trace buffer");
        return result;
    }

    void Transition(ID3D12Resource* resource, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition = {resource, 0, from, to};
        list_->ResourceBarrier(1, &barrier);
    }

    void Submit() {
        RequireDirectX(list_->Close(), "Close trace list");
        ID3D12CommandList* lists[]{list_.Get()};
        queue_->ExecuteCommandLists(1, lists);
        RequireDirectX(queue_->Signal(fence_.Get(), ++serial_), "Signal trace fence");
        // A null event synchronously waits for completion before allocator or staging reuse.
        RequireDirectX(fence_->SetEventOnCompletion(serial_, nullptr), "Wait for trace fence");
        RequireDirectX(device_->GetDeviceRemovedReason(), "D3D12 trace completion");
    }

public:
    D3D12Path(IDXGIAdapter* adapter, std::span<const std::byte> scene,
              std::span<const std::byte> nodes, std::span<const std::byte> primitives) {
        RequireDirectX(D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device_)),
                       "D3D12CreateDevice");
        D3D12_COMMAND_QUEUE_DESC queue{};
        queue.Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;
        RequireDirectX(device_->CreateCommandQueue(&queue, IID_PPV_ARGS(&queue_)), "Trace queue");
        RequireDirectX(device_->CreateCommandAllocator(queue.Type, IID_PPV_ARGS(&allocator_)), "Trace allocator");
        RequireDirectX(device_->CreateCommandList(0, queue.Type, allocator_.Get(), nullptr,
            IID_PPV_ARGS(&list_)), "Trace command list");
        RequireDirectX(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)), "Trace fence");

        // path-trace.hlsl binds t0, t2, t3, u1 and three uint4 constants at b4.
        D3D12_ROOT_PARAMETER params[5]{};
        for (UINT i = 0; i < 3; ++i) {
            params[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
            params[i].Descriptor.ShaderRegister = i == 0 ? 0 : i + 1;
        }
        params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
        params[3].Descriptor.ShaderRegister = 1;
        params[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[4].Constants = {4, 0, 12};
        D3D12_ROOT_SIGNATURE_DESC signature{5, params};
        ComPtr<ID3DBlob> blob;
        RequireDirectX(D3D12SerializeRootSignature(&signature, D3D_ROOT_SIGNATURE_VERSION_1,
            &blob, nullptr), "Serialize trace signature");
        RequireDirectX(device_->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
            IID_PPV_ARGS(&root_)), "Trace root signature");
        D3D12_COMPUTE_PIPELINE_STATE_DESC pso{};
        pso.pRootSignature = root_.Get();
#ifdef NXR_TRACE_USE_DXBC
        const auto& shader = DirectXTraceBytecode(true);
        pso.CS = {shader->GetBufferPointer(), shader->GetBufferSize()};
#else
        pso.CS = {kTraceDxil, sizeof(kTraceDxil)};
#endif
        RequireDirectX(device_->CreateComputePipelineState(&pso, IID_PPV_ARGS(&pipeline_)), "Trace PSO");
        const std::array data{scene, nodes, primitives};
        std::array<Buffer, 3> uploads;
        for (UINT i = 0; i < 3; ++i) {
            const auto bytes = std::max<std::size_t>(16, data[i].size());
            uploads[i] = Allocate(bytes, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
            void* mapped{};
            const D3D12_RANGE empty{};
            RequireDirectX(uploads[i]->Map(0, &empty, &mapped), "Map trace upload");
            if (!data[i].empty()) {
                std::memcpy(mapped, data[i].data(), data[i].size());
            } else {
                std::memset(mapped, 0, bytes);
            }
            uploads[i]->Unmap(0, nullptr);
            inputs_[i] = Allocate(bytes, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST);
            list_->CopyResource(inputs_[i].Get(), uploads[i].Get());
            Transition(inputs_[i].Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                       D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        }
        Submit();
    }

    void Dispatch(UINT count, UINT records, const void* params, bool final) {
        const auto bytes = UINT64(records) * sizeof(glm::vec4);
        constexpr auto uav = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        constexpr auto copy = D3D12_RESOURCE_STATE_COPY_SOURCE;
        if (!output_ || output_->GetDesc().Width < bytes) {
            auto output = Allocate(bytes, D3D12_HEAP_TYPE_DEFAULT, uav);
            readback_ = Allocate(bytes, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
            output_ = std::move(output);
        }
        RequireDirectX(allocator_->Reset(), "Reset trace allocator");
        RequireDirectX(list_->Reset(allocator_.Get(), pipeline_.Get()), "Reset trace list");
        list_->SetComputeRootSignature(root_.Get());
        for (UINT i = 0; i < 3; ++i) {
            list_->SetComputeRootShaderResourceView(i, inputs_[i]->GetGPUVirtualAddress());
        }
        list_->SetComputeRootUnorderedAccessView(3, output_->GetGPUVirtualAddress());
        list_->SetComputeRoot32BitConstants(4, 12, params, 0);
        list_->Dispatch((count + 63) / 64, 1, 1);
        if (final) {
            Transition(output_.Get(), uav, copy);
            list_->CopyBufferRegion(readback_.Get(), 0, output_.Get(), 0, bytes);
            Transition(output_.Get(), copy, uav);
        } else {
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
            barrier.UAV.pResource = output_.Get();
            list_->ResourceBarrier(1, &barrier);
        }
        Submit();
    }

    const glm::vec4* Map() {
        void* mapped{};
        RequireDirectX(readback_->Map(0, nullptr, &mapped), "Map trace result");
        return static_cast<const glm::vec4*>(mapped);
    }

    void Unmap() {
        const D3D12_RANGE empty{};
        readback_->Unmap(0, &empty);
    }
};
