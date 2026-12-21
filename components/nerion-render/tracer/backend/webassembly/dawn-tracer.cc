/**
 * @file dawn-tracer.cc
 * @brief Run the WebGPU software BVH and path integrator on a native Dawn queue.
 */

#include "../../trace-device.h"
#include "../../trace-device-scene.h"
#include "../../trace-exception.h"
#include "../../trace-gpu-work.h"
#include "../../../platform/webgpu/dawn-context.h"
#include <webassembly/shader/trace-sources.h>

#include <algorithm>
#include <array>
#include <stdexcept>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Create the native compute queue on first use by the path integrator.
 * @return Persistent context owning the storage limits and compute pipelines' device.
 * @throws std::runtime_error If hardware initialization fails.
 */
const DawnContext& PathDawnDevice() {
    static const DawnContext device;
    return device;
}

/**
 * @brief Compile the single path pipeline once for the shared Dawn device.
 * @param gpu Hardware device used by all native WebGPU jobs.
 * @return Reference-counted pipeline independent of scene contents and dispatch size.
 * @throws std::runtime_error If Dawn rejects the module or layout.
 */
wgpu::ComputePipeline PathPipeline(const DawnContext& gpu) {
    static const auto pipeline = [&] {
        wgpu::ComputePipelineDescriptor descriptor;
        descriptor.compute.module     = gpu.Shader(kWebGpuPathShader);
        descriptor.compute.entryPoint = "main";
        gpu.device_.PushErrorScope(wgpu::ErrorFilter::Validation);
        auto result = gpu.device_.CreateComputePipeline(&descriptor);
        gpu.Check();
        return result;
    }();
    return pipeline;
}

/**
 * @brief Retain one immutable scene and reusable per-tile staging allocations.
 * @details Each job owns a separate parameter buffer so submissions can interleave.
 */
class DawnPath final {
public:

    /**
     * @brief Upload the scene and BVH once per trace job.
     * @param primitives World triangles in traversal order.
     * @param packed Immutable scene and light records.
     * @param nodes Threaded BVH nodes.
     * @throws std::length_error If scene buffers exceed device limits.
     * @throws std::runtime_error If native WebGPU setup fails.
     */
    DawnPath(
        std::span<const TracePrimitive> primitives,
        const TraceDeviceScene&         packed,
        std::span<const TraceNode>      nodes)
        : gpu_(PathDawnDevice()),
          pipeline_(PathPipeline(gpu_)),
          node_count_(static_cast<unsigned>(nodes.size())) {
        std::vector<std::byte> scene(PackTraceDeviceStorage(packed));
        PackTraceDeviceStorage(packed, scene);
        constexpr auto kStorage = wgpu::BufferUsage::Storage;
        bindings_[0]            = gpu_.Buffer(kStorage, scene.size(), scene.data());
        bindings_[2]            = gpu_.Buffer(
            kStorage,
            std::max(nodes.size_bytes(), sizeof(TraceNode)),
            nodes.empty() ? nullptr : nodes.data());
        bindings_[3] = gpu_.Buffer(
            kStorage,
            std::max(primitives.size_bytes(), sizeof(TracePrimitive)),
            primitives.empty() ? nullptr : primitives.data());
        bindings_[4] = gpu_.Buffer(
            wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst, 3 * sizeof(glm::uvec4));
    }

    /**
     * @brief Dispatch an ordered sample range, mapping only the final batch.
     * @param firstPixel Global linear pixel origin.
     * @param extent Positive tile dimensions.
     * @param first First sample in this accumulation.
     * @param end One past the last sample.
     * @param pixels Linear frame sums owned by the integrator.
     * @param frame Full resolution, random seed and bounce limit.
     * @param lights Packed emitter count.
     * @param features Material and light feature flags.
     * @param work Adaptive batch sizing state.
     * @param stop Cooperative cancellation between dispatches.
     * @throws std::length_error If the tile exceeds device limits.
     * @throws std::runtime_error If staging or device validation fails.
     */
    void Render(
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
        const auto count  = static_cast<unsigned>(extent.width_) * extent.height_;
        const auto groups = (count + 63u) / 64u;
        if (groups > gpu_.limits_.maxComputeWorkgroupsPerDimension) {
            throw std::length_error("Dawn path dispatch exceeds device limits");
        }
        Reserve(count);
        RunTraceGpuBatches(work, count, first, end, stop, [&](unsigned sample, unsigned batch) {
            const std::array<glm::uvec4, 3> params{
                frame,
                glm::uvec4{static_cast<unsigned>(firstPixel), extent.width_,  count,                                  node_count_},
                glm::uvec4{                           sample,         batch, lights, (features << 1u) | unsigned(sample == first)}
            };
            gpu_.queue_.WriteBuffer(bindings_[4], 0, params.data(), sizeof(params));
            auto encoder = gpu_.device_.CreateCommandEncoder();
            auto pass    = encoder.BeginComputePass();
            pass.SetPipeline(pipeline_);
            pass.SetBindGroup(0, group_);
            pass.DispatchWorkgroups(groups);
            pass.End();

            /*
             * Preserve partial sums on the GPU. Queue ordering keeps uniform
             * writes and dispatches in sequence without a fence per sample.
             */
            const bool last   = sample + batch == end;
            auto       target = std::as_writable_bytes(std::span{tile_}.first(count));
            if (last) {
                encoder.CopyBufferToBuffer(bindings_[1], 0, read_, 0, target.size());
            }
            const auto commands = encoder.Finish();
            gpu_.queue_.Submit(1, &commands);
            if (last && !stop.stop_requested()) {
                gpu_.Read(read_, target);
                AccumulateTraceDeviceTile(firstPixel, extent, frame.x, tile_.data(), pixels);
            }
        });
    }

private:

    /**
     * @brief Grow both output buffers and renew the bindings only on a capacity miss.
     * @param count Required number of RGBA32F accumulation records.
     * @throws std::length_error For unsupported allocation sizes.
     * @throws std::runtime_error On resource validation errors.
     */
    void Reserve(unsigned count) {
        if (count <= tile_.size()) {
            return;
        }
        const auto bytes = count * sizeof(glm::vec4);
        bindings_[1] = gpu_.Buffer(wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc, bytes);
        read_        = gpu_.Buffer(wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst, bytes);
        std::array<wgpu::BindGroupEntry, 5> entries;
        for (unsigned i = 0; i < entries.size(); ++i) {
            entries[i].binding = i;
            entries[i].buffer  = bindings_[i];
            entries[i].size    = bindings_[i].GetSize();
        }
        wgpu::BindGroupDescriptor descriptor;
        descriptor.layout     = pipeline_.GetBindGroupLayout(0);
        descriptor.entryCount = entries.size();
        descriptor.entries    = entries.data();
        gpu_.device_.PushErrorScope(wgpu::ErrorFilter::Validation);
        group_ = gpu_.device_.CreateBindGroup(&descriptor);
        gpu_.Check();
        tile_.resize(count);
    }

    /**
     * @brief Shared hardware queue and immutable pipeline retained for this job.
     */
    const DawnContext&    gpu_;
    wgpu::ComputePipeline pipeline_;

    /**
     * @brief Threaded tree size and scene, sums, nodes, triangles and dispatch bindings.
     */
    unsigned                    node_count_;
    std::array<wgpu::Buffer, 5> bindings_;
    wgpu::BindGroup             group_;

    /**
     * @brief Readback allocation and host mirror sized to the largest submitted tile.
     */
    wgpu::Buffer           read_;
    std::vector<glm::vec4> tile_;
};

}

/**
 * @brief Discover the high-performance native WebGPU adapter.
 * @return One hardware adapter, or an empty inventory if initialization failed.
 */
std::vector<TraceDeviceInfo> ListWebGpuTraceDevices() {
    try {
        return {
            {TraceBackend::WEBGPU_COMPUTE, 0, PathDawnDevice().name_, TraceDeviceType::UNKNOWN}
        };
    } catch (const std::runtime_error&) {
        return {};
    }
}

/**
 * @brief Create a native WebGPU tile integrator retaining an uploaded scene.
 * @param primitives World-space triangles.
 * @param packed Immutable shading and lighting data.
 * @param options Frame size, sampling seed and bounce limit.
 * @param nodes Threaded traversal tree.
 * @param index Native adapter index, currently zero.
 * @param stop Cancellation before allocation.
 * @return Owning dispatch callback, empty after cancellation.
 * @throws TraceException For an unavailable adapter.
 * @throws std::runtime_error If the device cannot create the compute pipeline.
 * @throws std::length_error If the scene exceeds the native device limits.
 */
TraceTileRenderer MakeWebGpuPathTracer(
    std::span<const TracePrimitive> primitives,
    const TraceDeviceScene&         packed,
    const TraceOptions&             options,
    std::span<const TraceNode>      nodes,
    unsigned                        index,
    TraceStopToken                  stop) {
    if (stop.stop_requested()) {
        return {};
    }
    if (index != 0) {
        throw TraceException{TraceError::DEVICE_UNAVAILABLE, "Unknown native Dawn adapter"};
    }
    auto             path = std::make_shared<DawnPath>(primitives, packed, nodes);
    const glm::uvec4 frame{
        options.size_.width_, options.size_.height_, options.seed_, options.max_bounces_};
    return [path = std::move(path),
            frame,
            lights   = packed.light_count_,
            features = packed.shader_features_](
               std::size_t      pixel,
               PixelSize        extent,
               unsigned         first,
               unsigned         end,
               std::span<Color> sums,
               TraceGpuWork&    work,
               TraceStopToken   token) {
        path->Render(pixel, extent, first, end, sums, frame, lights, features, work, token);
    };
}

}
