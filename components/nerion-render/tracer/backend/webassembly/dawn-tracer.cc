/**
 * @file dawn-tracer.cc
 * @brief Run the WebGPU software BVH and path integrator on a native Dawn queue.
 */

#include "../../trace-device.h"
#include "../../trace-device-scene.h"
#include "../../trace-exception.h"
#include "../../trace-gpu-work.h"
#include "../../trace-scene-update.h"
#include "../../../platform/webgpu/dawn-context.h"
#include <webassembly/shader/trace-sources.h>

#include <algorithm>
#include <array>
#include <chrono>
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
 * @brief Retain a traversal tree, its current shading records and reusable tile storage.
 * @details Each job owns a separate parameter buffer so submissions can interleave.
 */
class DawnPath final {
public:

    /**
     * @brief Upload the scene and BVH once per trace job.
     * @param primitives World triangles in traversal order.
     * @param packed Immutable scene and light records.
     * @param nodes Threaded BVH nodes.
     * @param options Initial frame controls.
     * @throws std::length_error If scene buffers exceed device limits.
     * @throws std::runtime_error If native WebGPU setup fails.
     */
    DawnPath(
        std::span<const TracePrimitive> primitives,
        const TraceDeviceScene&         packed,
        std::span<const TraceNode>      nodes,
        const TraceOptions&             options)
        : gpu_(PathDawnDevice()),
          pipeline_(PathPipeline(gpu_)),
          node_count_(static_cast<unsigned>(nodes.size())) {
        UploadScene(packed, options);
        constexpr auto kStorage = wgpu::BufferUsage::Storage;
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
     * @brief Replace packed scene data or write only changed words in queue order.
     * @param packed Next shading records in traversal order.
     * @param options Frame and sampling controls for the next dispatch.
     * @param changes Borrowed edits for an idle device, null at first upload.
     * @throws std::length_error If a new binding exceeds device limits.
     * @throws std::runtime_error If the device rejects an updated binding.
     */
    void UploadScene(
        const TraceDeviceScene& packed,
        const TraceOptions&     options,
        const TraceSceneUpdate* changes = nullptr) {
        if (!changes || changes->repack_) {
            std::vector<std::byte> scene(PackTraceDeviceStorage(packed));
            PackTraceDeviceStorage(packed, scene);
            bindings_[0] = gpu_.Buffer(
                wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst,
                scene.size(),
                scene.data());
            if (!tile_.empty()) {
                BindScene();
            }
        } else if (changes->HasUploads()) {
            for (const auto& [offset, data] : changes->PackedWrites()) {
                if (!data.empty()) {
                    gpu_.queue_.WriteBuffer(bindings_[0], offset, data.data(), data.size());
                }
            }
        }
        frame_ = {options.size_.width_, options.size_.height_, options.seed_, options.max_bounces_};
        lights_   = packed.light_count_;
        features_ = packed.shader_features_;
    }

    /**
     * @brief Dispatch an ordered sample range, mapping only the final batch.
     * @param firstPixel Global linear pixel origin.
     * @param extent Positive tile dimensions.
     * @param first First sample in this accumulation.
     * @param end One past the last sample.
     * @param pixels Linear frame sums owned by the integrator.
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
        TraceGpuWork&    work,
        TraceStopToken   stop) {
        const auto count  = static_cast<unsigned>(extent.width_) * extent.height_;
        const auto groups = (count + 63u) / 64u;
        if (groups > gpu_.limits_.maxComputeWorkgroupsPerDimension) {
            throw std::length_error("Dawn path dispatch exceeds device limits");
        }
        Reserve(count);
        /*
         * A submit only queues work. The final map waits for the entire sample
         * interval, including every earlier batch in this tile. Keep the budget
         * stable until this readback and account for all completed paths.
         */
        using Clock      = std::chrono::steady_clock;
        const auto start = Clock::now();
        const auto limit = work.Samples(count, end - first);
        for (auto sample = first; sample < end && !stop.stop_requested();) {
            const auto                      batch = std::min(limit, end - sample);
            const std::array<glm::uvec4, 3> params{
                frame_,
                glm::uvec4{static_cast<unsigned>(firstPixel), extent.width_,   count,                                   node_count_},
                glm::uvec4{                           sample,         batch, lights_, (features_ << 1u) | unsigned(sample == first)}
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
                work.ObserveQueued(count, limit, end - first, Clock::now() - start);
                AccumulateTraceDeviceTile(firstPixel, extent, frame_.x, tile_.data(), pixels);
            }
            sample += batch;
        }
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
        BindScene();
        tile_.resize(count);
    }

    /**
     * @brief Refresh the binding group after a scene or tile allocation changes.
     * @throws std::runtime_error If the new bindings fail device validation.
     */
    void BindScene() {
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
    }

    /**
     * @brief Shared hardware queue and immutable pipeline retained for this job.
     */
    const DawnContext&    gpu_;
    wgpu::ComputePipeline pipeline_;

    /**
     * @brief Threaded tree size and scene, sums, nodes, triangles and dispatch bindings.
     */
    glm::uvec4                  frame_{};
    unsigned                    lights_{};
    unsigned                    features_{};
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
        /*
         * Preserve the physical class for device matching. In particular
         * the native Apple adapter can share the SoC's Metal denoiser.
         */
        const auto& gpu  = PathDawnDevice();
        auto        type = TraceDeviceType::UNKNOWN;
        if (gpu.adapter_type_ == wgpu::AdapterType::IntegratedGPU) {
            type = TraceDeviceType::INTEGRATED_GPU;
        } else if (gpu.adapter_type_ == wgpu::AdapterType::DiscreteGPU) {
            type = TraceDeviceType::DISCRETE_GPU;
        }
        return {
            {TraceBackend::WEBGPU_COMPUTE, 0, gpu.name_, type}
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
    auto path = std::make_shared<DawnPath>(primitives, packed, nodes, options);
    return {
        .dispatch_ =
            [path](
                std::size_t      pixel,
                PixelSize        extent,
                unsigned         first,
                unsigned         end,
                std::span<Color> sums,
                TraceGpuWork&    work,
                TraceStopToken   token) {
                path->Render(pixel, extent, first, end, sums, work, token);
            },
        .update_ =
            [path](const TraceSceneUpdate& changes) {
                path->UploadScene(changes.scene_, changes.options_, &changes);
                return true;
            }};
}

}
