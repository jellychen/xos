/**
 * @file trace-backend.h
 * @brief Execution devices for Nerion path tracing.
 */

#ifndef NXR_RENDER_TRACER_TRACE_BACKEND_H
#define NXR_RENDER_TRACER_TRACE_BACKEND_H

namespace XOS::Nerion {

/**
 * @brief Lock traversal, shading and path integration to one execution backend.
 */
enum class TraceBackend {
    /**
     * @brief Select one GPU before rendering. Prefer hardware ray tracing over compute.
     */
    AUTO,
    /**
     * @brief Traverse a software BVH across CPU cores.
     */
    CPU,
    /**
     * @brief Traverse a software BVH in a Metal compute kernel.
     */
    METAL_COMPUTE,
    /**
     * @brief Use a Metal acceleration structure and the native triangle intersector.
     */
    METAL_RAY_TRACING,
    /**
     * @brief Traverse a software BVH in a Vulkan compute shader.
     */
    VULKAN_COMPUTE,
    /**
     * @brief Use Vulkan acceleration structures and inline ray queries.
     */
    VULKAN_RAY_TRACING,
    /**
     * @brief Traverse a software BVH in a CUDA kernel.
     */
    CUDA,
    /**
     * @brief Traverse a software BVH in a Direct3D compute shader.
     */
    DIRECTX_COMPUTE,
    /**
     * @brief Traverse a software BVH using WebGPU on the browser's selected GPU adapter.
     */
    WEBGPU_COMPUTE,
    /**
     * @brief Execute the path integrator and software BVH on a Direct3D 12 compute queue.
     */
    D3D12_COMPUTE,
    /**
     * @brief Trace inline DXR 1.1 triangle queries on a Direct3D 12 compute queue.
     */
    D3D12_RAY_TRACING,
};

}  // namespace XOS::Nerion

#endif  // NXR_RENDER_TRACER_TRACE_BACKEND_H
