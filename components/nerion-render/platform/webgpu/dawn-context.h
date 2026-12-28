/**
 * @file dawn-context.h
 * @brief Native Dawn object creation, validation and memory transfer primitives.
 */

#ifndef NXR_RENDER_PLATFORM_WEBGPU_DAWN_CONTEXT_H
#define NXR_RENDER_PLATFORM_WEBGPU_DAWN_CONTEXT_H

#include <webgpu/webgpu_cpp.h>

#include <cstddef>
#include <span>
#include <string>
#include <string_view>

namespace XOS::Nerion::Detail {

/**
 * @brief Own one independent hardware context without allocating any rendering pipelines.
 * @details Each consumer creates its own instance, device and queue. Only the native
 * dispatch table is global. No queue fence or resource cache spans two consumers.
 */
class DawnContext final {
public:

    /**
     * @brief Select a physical device without a software fallback.
     * @throws std::runtime_error If the runtime cannot initialize a GPU.
     */
    DawnContext();

    /**
     * @brief Allocate a buffer and optionally initialize its contents.
     * @param usage Required binding and transfer operations.
     * @param bytes Capacity in bytes, aligned to four bytes.
     * @param data Optional initial bytes copied before return.
     * @return Owning device buffer.
     * @throws std::length_error For invalid capacities or device limits.
     */
    [[nodiscard]] wgpu::Buffer
    Buffer(wgpu::BufferUsage usage, std::size_t bytes, const void* data = nullptr) const;

    /**
     * @brief Wait for a submitted copy and read a staging buffer.
     * @param source Map-readable staging allocation.
     * @param destination Writable caller storage of the requested byte length.
     * @throws std::runtime_error On device loss or failed mapping.
     */
    void Read(const wgpu::Buffer& source, std::span<std::byte> destination) const;

    /**
     * @brief Compile a device-local WGSL program.
     * @param text WGSL module borrowed during creation.
     * @return Shader module retained by its caller.
     * @throws std::runtime_error On WGSL validation failure.
     */
    [[nodiscard]] wgpu::ShaderModule Shader(std::string_view text) const;

    /**
     * @brief Pop a validation scope opened on the calling thread.
     * @throws std::runtime_error For invalid pipelines or bindings.
     */
    void Check() const;

    /**
     * @brief Instance, device and queue in lifetime order.
     */
    wgpu::Instance instance_;
    wgpu::Device   device_;
    wgpu::Queue    queue_;

    /**
     * @brief Physical adapter name, hardware class and negotiated resource limits.
     */
    std::string       name_;
    wgpu::AdapterType adapter_type_{wgpu::AdapterType::Unknown};
    wgpu::Limits      limits_{};

    /**
     * @brief Finish a single synchronous native WebGPU operation.
     * @param future Callback registered with WaitAnyOnly.
     * @throws std::runtime_error If the runtime cannot wait for completion.
     */
    void Wait(wgpu::Future future) const;
};

}

#endif
