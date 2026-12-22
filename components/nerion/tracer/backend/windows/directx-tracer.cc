/**
 * @file directx-tracer.cc
 * @brief Dispatch the portable BVH traversal through Direct3D 11 and 12 compute.
 */

#include "../../trace-device.h"
#include "../../trace-device-scene.h"
#include "../../trace-exception.h"
#include "../../trace-gpu-work.h"
#include <windows/shader/trace-sources.h>

#include <d3d11.h>
#if defined(NXR_HAS_D3D12)
#include <d3d12.h>
#include <windows/shader/path-dxil.h>
#endif
#include <d3dcompiler.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>

namespace XOS::Nerion::Detail {
namespace {

using Microsoft::WRL::ComPtr;

/**
 * @brief Translate a Direct3D failure into a runtime adapter error.
 * @param status HRESULT returned by Direct3D.
 * @param operation Operation name for diagnostics.
 * @throws std::runtime_error If the operation failed.
 */
void RequireDirectX(HRESULT status, const char* operation) {
    if (FAILED(status)) {
        auto code = TraceError::DEVICE_FAILURE;
        if (status == E_OUTOFMEMORY) {
            code = TraceError::OUT_OF_MEMORY;
        } else if (
            status == DXGI_ERROR_DEVICE_REMOVED || status == DXGI_ERROR_DEVICE_RESET ||
            status == DXGI_ERROR_DEVICE_HUNG) {
            code = TraceError::DEVICE_LOST;
        }
        std::array<char, 8> value;
        const auto          end =
            std::to_chars(
                value.data(), value.data() + value.size(), static_cast<std::uint32_t>(status), 16)
                .ptr;
        throw TraceException{
            code, std::string{operation} + ": HRESULT 0x" + std::string(value.data(), end)};
    }
}

/**
 * @brief Open a DXGI adapter factory for the current desktop session.
 * @return Owned DXGI factory.
 */
ComPtr<IDXGIFactory1> OpenTraceDxgi() {
    ComPtr<IDXGIFactory1> factory;
    RequireDirectX(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf())), "CreateDXGIFactory1");
    return factory;
}

/**
 * @brief Look up the DXGI adapter at a backend-local index.
 * @param factory Open DXGI adapter factory.
 * @param index Native enumeration index.
 * @return Adapter, or an empty handle at the end of the list.
 */
ComPtr<IDXGIAdapter1> FindTraceDxgiAdapter(IDXGIFactory1& factory, unsigned index) {
    ComPtr<IDXGIAdapter1> adapter;
    const auto            status = factory.EnumAdapters1(index, adapter.GetAddressOf());
    if (status != DXGI_ERROR_NOT_FOUND) {
        RequireDirectX(status, "EnumAdapters1");
    }
    return adapter;
}

/**
 * @brief Convert a DXGI adapter name to UTF-8 for public device metadata.
 * @param name Null-terminated Windows adapter name.
 * @return UTF-8 name, with a generic fallback when conversion fails.
 */
std::string TraceDxgiName(const wchar_t* name) {
    const auto bytes = WideCharToMultiByte(CP_UTF8, 0, name, -1, nullptr, 0, nullptr, nullptr);
    if (bytes <= 1) {
        return "Direct3D GPU";
    }
    std::string result(bytes, '\0');
    if (!WideCharToMultiByte(CP_UTF8, 0, name, -1, result.data(), bytes, nullptr, nullptr)) {
        return "Direct3D GPU";
    }
    result.pop_back();
    return result;
}

/**
 * @brief Resolve the optional Windows shader compiler without a start-up import.
 * @return D3DCompile in the retained system or bundled runtime.
 */
decltype(&::D3DCompile) DirectXCompiler() {
    static const auto compiler = [] {
        for (const auto* name :
             {L"d3dcompiler_47.dll", L"d3dcompiler_46.dll", L"d3dcompiler_43.dll"}) {
            if (const auto library =
                    LoadLibraryExW(name, nullptr, LOAD_LIBRARY_SEARCH_DEFAULT_DIRS)) {
                return std::unique_ptr<std::remove_pointer_t<HMODULE>, decltype(&FreeLibrary)>{
                    library, FreeLibrary};
            }
        }
        throw TraceException{
            TraceError::BACKEND_UNAVAILABLE, "Direct3D shader compiler is unavailable"};
    }();
    const auto compile =
        reinterpret_cast<decltype(&::D3DCompile)>(GetProcAddress(compiler.get(), "D3DCompile"));
    if (!compile) {
        throw TraceException{
            TraceError::BACKEND_UNAVAILABLE, "Direct3D shader compiler lacks D3DCompile"};
    }
    return compile;
}

/**
 * @brief Compile the immutable HLSL program once for all Direct3D adapters.
 * @param source Embedded HLSL source.
 * @param entry Compute entry point.
 * @return Owned shader model 5 bytecode.
 */
ComPtr<ID3DBlob> CompileDirectXTrace(std::string_view source, const char* entry) {
    const auto       compile = DirectXCompiler();
    ComPtr<ID3DBlob> code, errors;
    const auto       status = compile(
        source.data(),
        source.size(),
        "nerion-trace.hlsl",
        nullptr,
        nullptr,
        entry,
        "cs_5_0",
        D3DCOMPILE_IEEE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3,
        0,
        code.GetAddressOf(),
        errors.GetAddressOf());
    if (FAILED(status) && errors) {
        throw std::runtime_error(std::string{
            static_cast<const char*>(errors->GetBufferPointer()), errors->GetBufferSize()});
    }
    RequireDirectX(status, "D3DCompile");
    return code;
}

/**
 * @brief Cache compiled HLSL for the selected kernel between render jobs.
 * @param path Whether to load the full path integrator.
 * @return Shared shader model 5 bytecode.
 */
const ComPtr<ID3DBlob>& DirectXTraceBytecode(bool path) {
    if (path) {
        static const auto bytecode = CompileDirectXTrace(kDirectXPathSource, "main");
        return bytecode;
    }
    static const auto bytecode = CompileDirectXTrace(kDirectXTraceSource, "TraceRays");
    return bytecode;
}

/**
 * @brief Own the hardware-only Direct3D device and a reusable compute command stream.
 */
#if defined(NXR_HAS_D3D12)
#include "d3d12-path.inl"
#endif

class DirectXTraceDevice final {
#if defined(NXR_HAS_D3D12)
    std::unique_ptr<D3D12Path> dx12_;
#endif
public:

    /**
     * @brief Create the Direct3D device, compile the shader and upload immutable scene buffers.
     * @param primitives Triangles in scene submission order.
     * @param nodes Threaded software BVH.
     * @param index DXGI adapter index returned by discovery.
     * @param pathScene Optional packed path scene for device integration.
     */
    void Initialize(
        std::span<const TracePrimitive> primitives,
        std::span<const TraceNode>      nodes,
        unsigned                        index,
        const TraceDeviceScene*         pathScene = nullptr, bool d3d12 = false) {
        const auto factory = OpenTraceDxgi();
        const auto adapter = FindTraceDxgiAdapter(*factory.Get(), index);
        if (!adapter) {
            throw TraceException{
                TraceError::DEVICE_UNAVAILABLE, "Requested Direct3D adapter disappeared"};
        }
#if defined(NXR_HAS_D3D12)
        if (d3d12 && pathScene) {
            std::vector<std::byte> storage(PackTraceDeviceStorage(*pathScene));
            PackTraceDeviceStorage(*pathScene, storage);
            node_count_ = static_cast<UINT>(nodes.size());
            dx12_ = std::make_unique<D3D12Path>(adapter.Get(), storage, std::as_bytes(nodes),
                                                std::as_bytes(primitives));
            return;
        }
#endif
        constexpr D3D_FEATURE_LEVEL kLevel = D3D_FEATURE_LEVEL_11_0;
        RequireDirectX(
            D3D11CreateDevice(
                adapter.Get(),
                D3D_DRIVER_TYPE_UNKNOWN,
                nullptr,
                D3D11_CREATE_DEVICE_SINGLETHREADED,
                &kLevel,
                1,
                D3D11_SDK_VERSION,
                device_.GetAddressOf(),
                nullptr,
                context_.GetAddressOf()),
            "D3D11CreateDevice");
        path_ = pathScene != nullptr;
        if (primitives.empty() && !path_) {
            return;
        }
        node_count_          = static_cast<UINT>(nodes.size());
        const auto& bytecode = DirectXTraceBytecode(path_);
        RequireDirectX(
            device_->CreateComputeShader(
                bytecode->GetBufferPointer(),
                bytecode->GetBufferSize(),
                nullptr,
                shader_.GetAddressOf()),
            "CreateComputeShader");
        primitives_ = CreateView(std::as_bytes(primitives), sizeof(TracePrimitive));
        nodes_      = CreateView(std::as_bytes(nodes), sizeof(TraceNode));
        if (pathScene) {
            std::vector<std::byte> storage(PackTraceDeviceStorage(*pathScene));
            PackTraceDeviceStorage(*pathScene, storage);
            scene_ = CreateView(storage, sizeof(std::uint32_t));
            const D3D11_QUERY_DESC completion{D3D11_QUERY_EVENT, 0};
            RequireDirectX(
                device_->CreateQuery(&completion, completed_.GetAddressOf()),
                "CreateQuery trace completion");
        }
        D3D11_BUFFER_DESC constants{};
        constants.ByteWidth = path_ ? 48 : 16;
        constants.Usage     = D3D11_USAGE_DEFAULT;
        constants.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        RequireDirectX(
            device_->CreateBuffer(&constants, nullptr, constants_.GetAddressOf()),
            "CreateBuffer constants");
    }

    /**
     * @brief Dispatch the closest-hit kernel and map a staging buffer for CPU shading.
     * @param rays Query input.
     * @param hits Matching result buffer.
     */
    void Query(std::span<const TraceRay> rays, std::span<TraceHit> hits) {
        if (rays.empty()) {
            return;
        }
        if (!node_count_) {
            std::ranges::fill(hits, TraceHit{});
            return;
        }
        if (capacity_ < rays.size()) {
            AllocateBatch(static_cast<UINT>(rays.size()));
        }
        const D3D11_BOX region{0, 0, 0, static_cast<UINT>(rays.size_bytes()), 1, 1};
        context_->UpdateSubresource(rays_.Get(), 0, &region, rays.data(), 0, 0);
        const std::array<UINT, 4> counts{static_cast<UINT>(rays.size()), node_count_, 0, 0};
        Dispatch(counts[0], counts.data());
        CopyOutput(static_cast<UINT>(hits.size_bytes()));
        const auto* const mapped = MapOutput();
        std::memcpy(hits.data(), mapped, hits.size_bytes());
        context_->Unmap(staging_.Get(), 0);
    }

    /**
     * @brief Accumulate bounded samples on the GPU and read the completed tile.
     * @param firstPixel Offset in the full frame.
     * @param extent Cropped tile size.
     * @param first Initial sample.
     * @param end Exclusive sample index.
     * @param pixels Full-frame accumulation.
     * @param frame Frame size, seed and bounce limit.
     * @param lights Number of punctual lights.
     * @param features Path shader feature flags.
     * @param work Adaptive path budget for this job.
     * @param stop Cancellation.
     */
    void IntegrateTile(
        std::size_t      firstPixel,
        PixelSize        extent,
        unsigned         first,
        unsigned         end,
        std::span<Color> pixels,
        glm::uvec4       frame,
        unsigned         lights,
        unsigned         features,
        TraceGpuWork&    work,
        TraceStopToken   stop) {
        const auto count = static_cast<UINT>(extent.width_) * extent.height_;
        const auto records = work.OutputCount(count);
#if defined(NXR_HAS_D3D12)
        const bool allocate = !dx12_ && capacity_ < records;
#else
        const bool allocate = capacity_ < records;
#endif
        if (allocate) {
            AllocateBatch(records);
        }
        RunTraceGpuBatches(work, count, first, end, stop, [&](unsigned sample, unsigned batch) {
            const std::array<glm::uvec4, 3> dispatch{
                frame,
                glm::uvec4{static_cast<unsigned>(firstPixel), extent.width_,  count,                                  node_count_},
                glm::uvec4{
                    sample, batch, work.LightWord(lights), (features << 1u) | unsigned(sample == first)}
            };
#if defined(NXR_HAS_D3D12)
            if (dx12_) {
                dx12_->Dispatch(count, records, dispatch.data(), sample + batch == end);
                return;
            }
#endif
            Dispatch(count, dispatch.data());
            if (sample + batch == end) {
                CopyOutput(records * sizeof(glm::vec4));
            }
            WaitForBatch(stop);
        });
        if (!stop.stop_requested()) {
#if defined(NXR_HAS_D3D12)
            if (dx12_) {
                const auto* sums = dx12_->Map();
                work.AccumulateGuides(firstPixel, extent, frame.x, sums);
                AccumulateTraceDeviceTile(firstPixel, extent, frame.x, sums, pixels);
                dx12_->Unmap();
                return;
            }
#endif
            const auto* sums = static_cast<const glm::vec4*>(MapOutput());
            if (!stop.stop_requested()) {
                work.AccumulateGuides(firstPixel, extent, frame.x, sums);
                AccumulateTraceDeviceTile(firstPixel, extent, frame.x, sums, pixels);
            }
            context_->Unmap(staging_.Get(), 0);
        }
    }

private:

    /**
     * @brief Wait at most one submitted batch before processing the next sample range.
     * @param stop Cancellation checked while polling the GPU completion event.
     */
    void WaitForBatch(TraceStopToken stop) {
        context_->End(completed_.Get());
        context_->Flush();
        unsigned polls{};
        while (!stop.stop_requested()) {
            const auto result =
                context_->GetData(completed_.Get(), nullptr, 0, D3D11_ASYNC_GETDATA_DONOTFLUSH);
            if (result != S_FALSE) {
                RequireDirectX(result, "GetData trace completion");
                return;
            }
            // A brief yield covers short kernels. Sleep on a busy queue to leave CPU time
            // for the application and the driver's submission thread.
            if (polls++ < 4) {
                std::this_thread::yield();
            } else {
                std::this_thread::sleep_for(std::chrono::microseconds{50});
            }
        }
    }

    /**
     * @brief Record one batch with the resources matching its shader variant.
     * @param count Rays or tile pixels.
     * @param parameters Matching constant-buffer layout.
     */
    void Dispatch(UINT count, const void* parameters) {
        context_->UpdateSubresource(constants_.Get(), 0, nullptr, parameters, 0, 0);
        const auto outputSlot = path_ ? 1u : 0u;
        if (path_) {
            const std::array<ID3D11ShaderResourceView*, 4> views{
                scene_.Get(), nullptr, nodes_.Get(), primitives_.Get()};
            context_->CSSetShaderResources(0, static_cast<UINT>(views.size()), views.data());
        } else {
            const std::array views{ray_view_.Get(), nodes_.Get(), primitives_.Get()};
            context_->CSSetShaderResources(0, static_cast<UINT>(views.size()), views.data());
        }
        context_->CSSetUnorderedAccessViews(outputSlot, 1, hit_view_.GetAddressOf(), nullptr);
        context_->CSSetConstantBuffers(path_ ? 4u : 0u, 1, constants_.GetAddressOf());
        context_->CSSetShader(shader_.Get(), nullptr, 0);
        context_->Dispatch((count + 63) / 64, 1, 1);

        // Unbind the output before transferring it, and unbind the rays for the next upload.
        ID3D11UnorderedAccessView* emptyOutput = nullptr;
        ID3D11ShaderResourceView*  emptyInput  = nullptr;
        context_->CSSetUnorderedAccessViews(outputSlot, 1, &emptyOutput, nullptr);
        context_->CSSetShaderResources(0, 1, &emptyInput);
    }

    /**
     * @brief Queue a transfer of the GPU result into the CPU-visible staging resource.
     * @param bytes Output extent to transfer.
     */
    void CopyOutput(UINT bytes) {
        const D3D11_BOX output{0, 0, 0, bytes, 1, 1};
        context_->CopySubresourceRegion(staging_.Get(), 0, 0, 0, 0, hits_.Get(), 0, &output);
    }

    /**
     * @brief Map the staged result. The caller releases the mapping.
     * @return Mapped staging data.
     */
    const void* MapOutput() {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        RequireDirectX(
            context_->Map(staging_.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Map trace hits");
        return mapped.pData;
    }

    /**
     * @brief Create an immutable structured buffer whose view retains the allocation.
     * @param source Scene bytes to upload.
     * @param stride Bytes per element.
     * @return An owned shader-resource view.
     */
    ComPtr<ID3D11ShaderResourceView> CreateView(std::span<const std::byte> source, UINT stride) {
        constexpr std::array<std::byte, sizeof(TracePrimitive)> dummy{};
        if (source.empty()) {
            source = std::span{dummy}.first(stride);
        }
        if (source.size() > std::numeric_limits<UINT>::max()) {
            throw std::length_error("Direct3D trace buffer exceeds the API byte limit");
        }
        D3D11_BUFFER_DESC descriptor{};
        descriptor.ByteWidth           = static_cast<UINT>(source.size());
        descriptor.Usage               = D3D11_USAGE_IMMUTABLE;
        descriptor.BindFlags           = D3D11_BIND_SHADER_RESOURCE;
        descriptor.MiscFlags           = path_ ? D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS
                                               : D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        descriptor.StructureByteStride = path_ ? 0 : stride;
        const D3D11_SUBRESOURCE_DATA data{source.data(), 0, 0};
        ComPtr<ID3D11Buffer>         buffer;
        RequireDirectX(
            device_->CreateBuffer(&descriptor, &data, buffer.GetAddressOf()), "CreateBuffer scene");
        ComPtr<ID3D11ShaderResourceView> view;
        D3D11_SHADER_RESOURCE_VIEW_DESC  raw{};
        raw.Format               = DXGI_FORMAT_R32_TYPELESS;
        raw.ViewDimension        = D3D11_SRV_DIMENSION_BUFFEREX;
        raw.BufferEx.NumElements = descriptor.ByteWidth / sizeof(std::uint32_t);
        raw.BufferEx.Flags       = D3D11_BUFFEREX_SRV_FLAG_RAW;
        RequireDirectX(
            device_->CreateShaderResourceView(
                buffer.Get(), path_ ? &raw : nullptr, view.GetAddressOf()),
            "CreateShaderResourceView scene");
        return view;
    }

    /**
     * @brief Grow reusable input, result and staging buffers for a larger batch.
     * @param count Number of query slots to allocate.
     */
    void AllocateBatch(UINT count) {
        // Drop the old views as well as their buffers before requesting more memory.
        capacity_ = 0;
        ray_view_.Reset();
        hit_view_.Reset();
        rays_.Reset();
        hits_.Reset();
        staging_.Reset();

        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth           = count * sizeof(TraceRay);
        desc.Usage               = D3D11_USAGE_DEFAULT;
        desc.BindFlags           = D3D11_BIND_SHADER_RESOURCE;
        desc.MiscFlags           = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        desc.StructureByteStride = sizeof(TraceRay);
        if (!path_) {
            RequireDirectX(
                device_->CreateBuffer(&desc, nullptr, rays_.GetAddressOf()),
                "CreateBuffer trace rays");
            RequireDirectX(
                device_->CreateShaderResourceView(rays_.Get(), nullptr, ray_view_.GetAddressOf()),
                "CreateShaderResourceView trace rays");
        }
        desc.ByteWidth           = count * sizeof(TraceHit);
        desc.BindFlags           = D3D11_BIND_UNORDERED_ACCESS;
        desc.MiscFlags           = path_ ? D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS
                                         : D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        desc.StructureByteStride = path_ ? 0 : sizeof(TraceHit);
        RequireDirectX(
            device_->CreateBuffer(&desc, nullptr, hits_.GetAddressOf()),
            "CreateBuffer trace results");
        D3D11_UNORDERED_ACCESS_VIEW_DESC view{};
        view.Format             = path_ ? DXGI_FORMAT_R32_TYPELESS : DXGI_FORMAT_UNKNOWN;
        view.ViewDimension      = D3D11_UAV_DIMENSION_BUFFER;
        view.Buffer.NumElements = path_ ? desc.ByteWidth / sizeof(std::uint32_t) : count;
        view.Buffer.Flags       = path_ ? D3D11_BUFFER_UAV_FLAG_RAW : 0;
        RequireDirectX(
            device_->CreateUnorderedAccessView(hits_.Get(), &view, hit_view_.GetAddressOf()),
            "CreateUnorderedAccessView trace results");
        desc.Usage               = D3D11_USAGE_STAGING;
        desc.BindFlags           = 0;
        desc.CPUAccessFlags      = D3D11_CPU_ACCESS_READ;
        desc.MiscFlags           = 0;
        desc.StructureByteStride = 0;
        RequireDirectX(
            device_->CreateBuffer(&desc, nullptr, staging_.GetAddressOf()),
            "CreateBuffer trace staging");
        capacity_ = count;
    }

    /**
     * @brief Hardware device, immediate context and its compiled compute pipeline.
     */
    ComPtr<ID3D11Device>        device_;
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<ID3D11ComputeShader> shader_;

    /**
     * @brief Shared scene and reusable batch resources, held until the trace job ends.
     */
    ComPtr<ID3D11Buffer>              rays_, hits_, constants_, staging_;
    ComPtr<ID3D11ShaderResourceView>  ray_view_, nodes_, primitives_, scene_;
    ComPtr<ID3D11UnorderedAccessView> hit_view_;
    ComPtr<ID3D11Query>               completed_;

    /**
     * @brief Batch capacity in rays and uploaded software node count.
     */
    UINT capacity_{}, node_count_{};
    bool path_{};
};

}  // namespace

TraceTileRenderer MakeDirectXPathTracer(
    std::span<const TracePrimitive> primitives,
    const TraceDeviceScene&         packed,
    const TraceOptions&             options,
    std::span<const TraceNode>      nodes,
    unsigned                        index,
    TraceStopToken                  stop,
    bool                            d3d12) {
    if (stop.stop_requested()) {
        return {};
    }
    auto device = std::make_shared<DirectXTraceDevice>();
    device->Initialize(primitives, nodes, index, &packed, d3d12);
    return
        [device = std::move(device),
         frame =
             glm::uvec4{
                 options.size_.width_, options.size_.height_, options.seed_, options.max_bounces_},
         lights   = packed.light_count_,
         features = packed.shader_features_](
            std::size_t      pixel,
            PixelSize        extent,
            unsigned         first,
            unsigned         end,
            std::span<Color> sums,
            TraceGpuWork&    work,
            TraceStopToken   token) {
            device->IntegrateTile(
                pixel, extent, first, end, sums, frame, lights, features, work, token);
        };
}

/**
 * @brief Create the worker-local Direct3D compute intersector.
 * @param primitives World triangles uploaded once.
 * @param nodes Trace BVH nodes uploaded once.
 * @param deviceIndex DXGI backend device index.
 * @return Batch callable retaining the Direct3D device and resources.
 */
TraceQueries MakeDirectXTracer(
    std::span<const TracePrimitive> primitives,
    std::span<const TraceNode>      nodes,
    unsigned                        deviceIndex) {
    auto device = std::make_shared<DirectXTraceDevice>();
    device->Initialize(primitives, nodes, deviceIndex);
    return [device = std::move(device)](std::span<const TraceRay> rays, std::span<TraceHit> hits) {
        device->Query(rays, hits);
    };
}

/**
 * @brief Enumerate DXGI adapters capable of the requested Direct3D compute version.
 * @return Compatible hardware adapters with their DXGI indices and memory sizes.
 */
std::vector<TraceDeviceInfo> ListDirectXTraceDevices(bool d3d12) {
    const auto                   factory = OpenTraceDxgi();
    std::vector<TraceDeviceInfo> devices;
    for (unsigned index = 0;; ++index) {
        const auto adapter = FindTraceDxgiAdapter(*factory.Get(), index);
        if (!adapter) {
            break;
        }
        DXGI_ADAPTER_DESC1 description{};
        if (FAILED(adapter->GetDesc1(&description)) ||
            (description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
            continue;
        }
        constexpr D3D_FEATURE_LEVEL kLevel = D3D_FEATURE_LEVEL_11_0;
#if defined(NXR_HAS_D3D12)
        if (d3d12) {
            if (FAILED(D3D12CreateDevice(adapter.Get(), kLevel, __uuidof(ID3D12Device), nullptr))) {
                continue;
            }
        } else
#endif
        if (FAILED(D3D11CreateDevice(
                adapter.Get(),
                D3D_DRIVER_TYPE_UNKNOWN,
                nullptr,
                0,
                &kLevel,
                1,
                D3D11_SDK_VERSION,
                nullptr,
                nullptr,
                nullptr))) {
            continue;
        }
        // DXGI 1.1 reports separate VRAM but does not expose a UMA flag. Small firmware
        // reservations and unusual adapters remain unknown instead of claiming discrete hardware.
        constexpr auto kLikelyDiscrete = std::uint64_t{512} * 1024 * 1024;
        const auto     type =
            (description.Flags & DXGI_ADAPTER_FLAG_REMOTE) ? TraceDeviceType::VIRTUAL_GPU
                : description.DedicatedVideoMemory >= kLikelyDiscrete ? TraceDeviceType::DISCRETE_GPU
                                                                      : TraceDeviceType::UNKNOWN;
        devices.push_back(
            {d3d12 ? TraceBackend::D3D12_COMPUTE : TraceBackend::DIRECTX_COMPUTE,
             index,
             TraceDxgiName(description.Description),
             type,
             description.VendorId,
             description.DeviceId,
             description.DedicatedVideoMemory});
        /*
         * DXGI and OIDN enumerate adapters independently. Preserve the OS identity.
         */
        auto& luid = devices.back().luid_.emplace();
        static_assert(sizeof(description.AdapterLuid) == sizeof(luid));
        std::memcpy(luid.data(), &description.AdapterLuid, luid.size());
    }
    if (!d3d12 && !devices.empty()) {
        (void)DirectXCompiler();
    }
    return devices;
}

}  // namespace XOS::Nerion::Detail
