/**
 * @file trace-backend.h
 * @brief Execution devices for Nerion path tracing.
 */

#ifndef NXR_TRACER_TRACE_BACKEND_H
#define NXR_TRACER_TRACE_BACKEND_H

namespace XOS::Nerion {

/**
 * @brief Select a device for closest-hit and visibility queries.
 */
enum class TraceBackend {
    /**
     * @brief Try hardware ray tracing, GPU BVH traversal, then the multicore CPU.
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
};

}  // namespace XOS::Nerion

#endif  // NXR_TRACER_TRACE_BACKEND_H
