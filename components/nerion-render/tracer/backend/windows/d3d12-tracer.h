/**
 * @file d3d12-tracer.h
 * @brief Discover Direct3D 12 adapters and execute full path integration on a compute queue.
 */

#ifndef NXR_RENDER_NERION_TRACER_BACKEND_WINDOWS_D3D12_TRACER_H
#define NXR_RENDER_NERION_TRACER_BACKEND_WINDOWS_D3D12_TRACER_H

#include "../../trace-device.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Enumerate adapters supporting the requested Windows traversal path.
 * @param backend Direct3D 12 compute or inline DXR.
 * @return Matching hardware adapters with DXGI ordinals and stable local identifiers.
 * @throws TraceException If DXGI or the required shader compiler is unavailable.
 */
[[nodiscard]] std::vector<TraceDeviceInfo> ListD3D12TraceDevices(TraceBackend backend);

/**
 * @brief Upload the frame and create a job-local Direct3D 12 tile renderer.
 * @param primitives World-space triangles in face order.
 * @param packed Packed shading data.
 * @param options Frame size and sampling controls.
 * @param nodes Threaded BVH, empty for DXR.
 * @param device Selected DXGI adapter and traversal mode.
 * @param stop Cancellation token checked before and after device setup.
 * @return Tile callback owning the GPU resources or an empty callback on cancellation.
 * @throws std::runtime_error For failed device initialization.
 */
[[nodiscard]] TraceTileRenderer MakeD3D12PathTracer(
    std::span<const TracePrimitive> primitives,
    const TraceDeviceScene&         packed,
    const TraceOptions&             options,
    std::span<const TraceNode>      nodes,
    const TraceDeviceInfo&          device,
    TraceStopToken                  stop);

}

#endif
