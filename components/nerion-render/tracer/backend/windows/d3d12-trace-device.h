/**
 * @file d3d12-trace-device.h
 * @brief Own Direct3D 12 trace resources across frames with matching world geometry.
 */

#ifndef NXR_RENDER_NERION_TRACER_BACKEND_WINDOWS_D3D12_TRACE_DEVICE_H
#define NXR_RENDER_NERION_TRACER_BACKEND_WINDOWS_D3D12_TRACE_DEVICE_H

#include "../../trace-device.h"
#include "../../trace-device-scene.h"
#include "d3d12-pipeline.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Serialize path dispatches and readback on the rendering worker.
 * @details The worker waits for each batch before reusing the allocator or releasing buffers.
 */
class D3D12TraceDevice final {
public:

    /**
     * @brief Select the adapter and upload immutable world and shading inputs.
     * @param primitives World-space triangles.
     * @param packed Device material and lighting streams.
     * @param options Dimensions, sample seed and path limits.
     * @param nodes Software BVH for the compute path.
     * @param device Requested DXGI hardware adapter and traversal mode.
     * @throws std::runtime_error On a failed resource or pipeline operation.
     */
    D3D12TraceDevice(
        std::span<const TracePrimitive> primitives,
        const TraceDeviceScene&         packed,
        const TraceOptions&             options,
        std::span<const TraceNode>      nodes,
        const TraceDeviceInfo&          device);

    /**
     * @brief Refresh frame inputs while preserving the software BVH or DXR structures.
     * @param changes Next scene snapshot and its changed ranges.
     * @throws TraceException On failed resource creation, transfer or device loss.
     * @throws std::length_error If the packed scene exceeds the shader address range.
     */
    void Update(const TraceSceneUpdate& changes);

    /**
     * @brief Integrate one full slice before committing any contribution to the host frame.
     * @param pixel First pixel in row-major order.
     * @param extent Cropped tile dimensions.
     * @param first Initial sample index.
     * @param end Exclusive sample limit.
     * @param sums Full-frame premultiplied color sums.
     * @param work Shared per-job timing and optional first-hit guides.
     * @param stop Cancellation between completed dispatches.
     * @throws TraceException On GPU or readback failure.
     */
    void Render(
        std::size_t      pixel,
        PixelSize        extent,
        unsigned         first,
        unsigned         end,
        std::span<Color> sums,
        TraceGpuWork&    work,
        TraceStopToken   stop);

private:

    /**
     * @brief COM owner for buffers and acceleration structures.
     */
    using Buffer = Microsoft::WRL::ComPtr<ID3D12Resource>;

    /**
     * @brief Allocate an aligned row-major buffer on the selected heap.
     * @param bytes Requested byte size.
     * @param heap GPU, upload or readback heap.
     * @param state Required initial state.
     * @param writable Request unordered-access storage for the GPU.
     * @return Owned buffer.
     * @throws TraceException If allocation fails.
     */
    [[nodiscard]] Buffer Allocate(
        UINT64                bytes,
        D3D12_HEAP_TYPE       heap,
        D3D12_RESOURCE_STATES state,
        bool                  writable = false);

    /**
     * @brief Transfer immutable bytes to a device-local SRV.
     * @param bytes Source borrowed until the copy completes.
     * @return Owned buffer with a nonzero GPU address even for empty scenes.
     * @throws TraceException On transfer failure.
     */
    [[nodiscard]] Buffer Upload(std::span<const std::byte> bytes);

    /**
     * @brief Build the triangle BLAS followed by one identity TLAS instance.
     * @param count Nonzero triangle count in submission order.
     * @throws TraceException If the requested DXR path fails.
     */
    void BuildHierarchy(UINT count);

    /**
     * @brief Recycle command storage after a completed fence.
     * @throws TraceException If the allocator or list cannot be reset.
     */
    void Begin();

    /**
     * @brief Submit and drain the command list before allowing resource reuse.
     * @throws TraceException For submission failure or device removal.
     */
    void Finish();

    /**
     * @brief Device, serial compute stream, fence timeline and immutable pipeline objects.
     */
    Microsoft::WRL::ComPtr<ID3D12Device>              device_;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue>        queue_;
    Microsoft::WRL::ComPtr<ID3D12CommandAllocator>    allocator_;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> commands_;
    Microsoft::WRL::ComPtr<ID3D12Fence>               fence_;
    UINT64                                            sequence_{};
    Microsoft::WRL::ComPtr<ID3D12RootSignature>       root_;
    Microsoft::WRL::ComPtr<ID3D12PipelineState>       pipeline_;

    /**
     * @brief Current scene data, fixed triangles and traversal buffers including the DXR BLAS.
     */
    Buffer scene_, primitives_, hierarchy_, bottom_;

    /**
     * @brief One upload page reused for small edits after the previous copy fence retires.
     */
    Buffer edit_upload_;

    /**
     * @brief Device sums, CPU staging storage and allocated float4 record count.
     */
    Buffer output_, readback_;
    UINT   capacity_{};

    /**
     * @brief Width, height, seed, bounce count, traversal size and packed shader flags.
     */
    glm::uvec4 frame_;
    unsigned   size_{}, lights_{}, features_{};
};

}

#endif
