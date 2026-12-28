/**
 * @file dawn-context.cc
 * @brief Initialize native WebGPU and synchronize host readback through Dawn futures.
 */

#include "dawn-context.h"

#if defined(NXR_RENDER_DAWN_COMBINED)
#include <dawn/dawn_proc.h>
#include <dawn/native/DawnNative.h>
#endif

#include <cstring>
#include <limits>
#include <mutex>
#include <utility>
#include <stdexcept>
#include <string>

namespace XOS::Nerion::Detail {

/**
 * @brief Select a native high-performance adapter that supports synchronous readback.
 * @throws std::runtime_error If instance creation, discovery or device negotiation fails.
 */
DawnContext::DawnContext() {
#if defined(NXR_RENDER_DAWN_COMBINED)

    /*
     * The combined archive exports one process-wide dispatch table. Install it
     * once even if two independent contexts are first created concurrently.
     * A monolithic webgpu_dawn installation already routes its own API calls.
     */
    static std::once_flag dispatch;
    std::call_once(dispatch, [] { dawnProcSetProcs(&dawn::native::GetProcs()); });
#endif
    constexpr auto           kTimed = wgpu::InstanceFeatureName::TimedWaitAny;
    wgpu::InstanceDescriptor descriptor;
    descriptor.requiredFeatures     = &kTimed;
    descriptor.requiredFeatureCount = 1;
    instance_                       = wgpu::CreateInstance(&descriptor);
    if (!instance_) {
        throw std::runtime_error("Dawn instance creation failed");
    }

    /*
     * WaitAnyOnly keeps adapter publication on this thread.
     */
    wgpu::RequestAdapterOptions request;
    request.powerPreference = wgpu::PowerPreference::HighPerformance;
    wgpu::Adapter adapter;
    Wait(instance_.RequestAdapter(
        &request,
        wgpu::CallbackMode::WaitAnyOnly,
        [&](wgpu::RequestAdapterStatus status, wgpu::Adapter selected, wgpu::StringView) {
            if (status == wgpu::RequestAdapterStatus::Success) {
                adapter = std::move(selected);
            }
        }));
    wgpu::AdapterInfo info;
    if (!adapter || !adapter.GetInfo(&info) || info.adapterType == wgpu::AdapterType::CPU ||
        info.backendType == wgpu::BackendType::Null) {
        throw std::runtime_error("No Dawn hardware adapter available");
    }
    adapter_type_ = info.adapterType;
    name_         = std::string_view{info.device};
    if (name_.empty()) {
        name_ = std::string_view{info.description};
    }
    if (name_.empty()) {
        name_ = "Dawn GPU";
    }
    /*
     * Packed path scenes share one read-only storage binding. Request
     * the actual hardware buffer limits, as on browser WebGPU. Requesting
     * capacity does not allocate memory or enable optional GPU features.
     */
    wgpu::Limits           available{};
    wgpu::Limits           requested{};
    wgpu::DeviceDescriptor deviceDescriptor{};
    if (adapter.GetLimits(&available)) {
        requested.maxBufferSize               = available.maxBufferSize;
        requested.maxStorageBufferBindingSize = available.maxStorageBufferBindingSize;
        deviceDescriptor.requiredLimits       = &requested;
    }
    device_ = adapter.CreateDevice(&deviceDescriptor);
    if (!device_ || !device_.GetLimits(&limits_)) {
        throw std::runtime_error("Dawn device creation failed");
    }
    queue_ = device_.GetQueue();
}

/**
 * @brief Wait for one future without pumping unrelated application callbacks.
 * @param future Native future with a synchronous completion callback.
 * @throws std::runtime_error On wait failure.
 */
void DawnContext::Wait(wgpu::Future future) const {
    if (instance_.WaitAny(future, std::numeric_limits<std::uint64_t>::max()) !=
        wgpu::WaitStatus::Success) {
        throw std::runtime_error("Dawn wait failed");
    }
}

/**
 * @brief Allocate aligned GPU storage and optionally upload a host copy.
 * @param usage Buffer binding and access flags.
 * @param bytes Nonzero four-byte-aligned capacity.
 * @param data Optional source spanning the entire allocation.
 * @return New reference-counted GPU buffer.
 * @throws std::length_error For invalid or oversized buffers.
 */
wgpu::Buffer DawnContext::Buffer(wgpu::BufferUsage usage, std::size_t bytes, const void* data)
    const {
    const bool storage = (usage & wgpu::BufferUsage::Storage) != wgpu::BufferUsage::None;
    if (!bytes || bytes % 4 || bytes > limits_.maxBufferSize ||
        (storage && bytes > limits_.maxStorageBufferBindingSize)) {
        throw std::length_error(
            "Invalid Dawn buffer size " + std::to_string(bytes) + ", device limit " +
            std::to_string(limits_.maxBufferSize) + ", storage binding limit " +
            std::to_string(limits_.maxStorageBufferBindingSize));
    }
    wgpu::BufferDescriptor descriptor;
    descriptor.usage = data ? usage | wgpu::BufferUsage::CopyDst : usage;
    descriptor.size  = bytes;
    auto buffer      = device_.CreateBuffer(&descriptor);
    if (data) {
        queue_.WriteBuffer(buffer, 0, data, bytes);
    }
    return buffer;
}

/**
 * @brief Map only the populated range of the staging buffer.
 * @param source Storage written by a preceding GPU copy.
 * @param destination Caller-owned byte span.
 * @throws std::runtime_error If mapping or waiting fails.
 */
void DawnContext::Read(const wgpu::Buffer& source, std::span<std::byte> destination) const {
    const auto bytes = destination.size();
    bool       ready = false;
    Wait(source.MapAsync(
        wgpu::MapMode::Read,
        0,
        bytes,
        wgpu::CallbackMode::WaitAnyOnly,
        [&](wgpu::MapAsyncStatus status, wgpu::StringView) {
            ready = status == wgpu::MapAsyncStatus::Success;
        }));
    if (!ready) {
        throw std::runtime_error("Dawn readback failed");
    }
    const auto* mapped = source.GetConstMappedRange(0, bytes);
    if (mapped) {
        std::memcpy(destination.data(), mapped, bytes);
    }
    source.Unmap();
    if (!mapped) {
        throw std::runtime_error("Dawn returned an empty mapping");
    }
}

/**
 * @brief Validate the WGSL source before creating a pipeline.
 * @param text Device-local shader program.
 * @return Validated module.
 * @throws std::runtime_error For shader compilation errors.
 */
wgpu::ShaderModule DawnContext::Shader(std::string_view text) const {
    wgpu::ShaderSourceWGSL code;
    code.code = text;
    wgpu::ShaderModuleDescriptor descriptor;
    descriptor.nextInChain = &code;
    device_.PushErrorScope(wgpu::ErrorFilter::Validation);
    auto module = device_.CreateShaderModule(&descriptor);
    Check();
    return module;
}

/**
 * @brief Complete the current validation scope before publishing GPU resources.
 * @throws std::runtime_error With the native error message on failure.
 */
void DawnContext::Check() const {
    std::string error;
    Wait(device_.PopErrorScope(
        wgpu::CallbackMode::WaitAnyOnly,
        [&](wgpu::PopErrorScopeStatus status, wgpu::ErrorType type, wgpu::StringView message) {
            if (status != wgpu::PopErrorScopeStatus::Success || type != wgpu::ErrorType::NoError) {
                error = "Dawn validation failed ";
                error += std::string_view{message};
            }
        }));
    if (!error.empty()) {
        throw std::runtime_error(error);
    }
}

}
