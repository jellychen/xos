/**
 * @file d3d12-tracer.cc
 * @brief Select Windows hardware and bind job-local Direct3D 12 integration.
 */

#include "d3d12-tracer.h"
#include "d3d12-trace-device.h"
#include "directx-tracer.h"

#include <cstring>
#include <utility>

namespace XOS::Nerion::Detail {

/**
 * @brief Require real hardware and inspect DXR and shader model support independently.
 * @param backend Requested Direct3D 12 traversal implementation.
 * @return Compatible adapters in DXGI order, including the LUID used by OIDN.
 * @throws TraceException On DXGI enumeration failure.
 */
std::vector<TraceDeviceInfo> ListD3D12TraceDevices(TraceBackend backend) {
    const auto                   factory  = OpenTraceDxgi();
    const bool                   hardware = backend == TraceBackend::D3D12_RAY_TRACING;
    std::vector<TraceDeviceInfo> devices;

    /*
     * Retain native ordinals even when software adapters or older GPUs are skipped.
     */
    for (unsigned index = 0;; ++index) {
        const auto adapter = FindTraceDxgiAdapter(*factory.Get(), index);
        if (!adapter) {
            break;
        }
        DXGI_ADAPTER_DESC1                   desc{};
        Microsoft::WRL::ComPtr<ID3D12Device> device;
        if (FAILED(adapter->GetDesc1(&desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) ||
            FAILED(D3D12CreateDevice(
                adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(device.GetAddressOf()))) ||
            (hardware && !SupportsInlineQueries(*device.Get()))) {
            continue;
        }

        /*
         * Use the architecture query to distinguish integrated memory without guessing
         * from the size of a firmware reservation.
         */
        D3D12_FEATURE_DATA_ARCHITECTURE architecture{};
        auto                            type = TraceDeviceType::UNKNOWN;
        if (SUCCEEDED(device->CheckFeatureSupport(
                D3D12_FEATURE_ARCHITECTURE, &architecture, sizeof(architecture)))) {
            type =
                architecture.UMA ? TraceDeviceType::INTEGRATED_GPU : TraceDeviceType::DISCRETE_GPU;
        }
        auto& info                = devices.emplace_back();
        info.backend_             = backend;
        info.index_               = index;
        info.name_                = TraceDxgiName(desc.Description);
        info.type_                = type;
        info.vendor_id_           = desc.VendorId;
        info.device_id_           = desc.DeviceId;
        info.device_memory_bytes_ = desc.DedicatedVideoMemory;
        auto& luid                = info.luid_.emplace();
        static_assert(sizeof(luid) == sizeof(desc.AdapterLuid));
        std::memcpy(luid.data(), &desc.AdapterLuid, luid.size());
    }
    return devices;
}

/**
 * @brief Prepare one adapter and share it between the render worker's tile callbacks.
 * @param primitives Triangle coordinates in packed face order.
 * @param packed Immutable scene storage.
 * @param options Per-frame sampling and dispatch settings.
 * @param nodes Threaded BVH used by the compute variant.
 * @param device Selected adapter identity.
 * @param stop Cancellation before or after a blocking GPU operation.
 * @return Owning tile renderer or an empty callback after cancellation.
 * @throws std::runtime_error For device setup errors.
 */
TraceTileRenderer MakeD3D12PathTracer(
    std::span<const TracePrimitive> primitives,
    const TraceDeviceScene&         packed,
    const TraceOptions&             options,
    std::span<const TraceNode>      nodes,
    const TraceDeviceInfo&          device,
    TraceStopToken                  stop) {
    if (stop.stop_requested()) {
        return {};
    }
    auto job = std::make_shared<D3D12TraceDevice>(primitives, packed, options, nodes, device);
    if (stop.stop_requested()) {
        return {};
    }
    return {
        .dispatch_ =
            [job](
                std::size_t      pixel,
                PixelSize        extent,
                unsigned         first,
                unsigned         end,
                std::span<Color> sums,
                TraceGpuWork&    work,
                TraceStopToken   token) {
                job->Render(pixel, extent, first, end, sums, work, token);
            },
        .update_ =
            [job](const TraceSceneUpdate& changes) {
                job->Update(changes);
                return true;
            }};
}

}
