/**
 * @file webgpu-tracer.cc
 * @brief Execute asynchronous WebGPU queries through Emscripten's Asyncify boundary.
 */

#include "../../trace-device.h"
#include "../../trace-device-scene.h"
#include "../../trace-exception.h"
#include "../../trace-gpu-work.h"
#include <webassembly/shader/trace-sources.h>

#include <emscripten.h>

#include <algorithm>
#include <stdexcept>
#include <string_view>

namespace XOS::Nerion::Detail {
namespace {

// clang-format off
/**
 * @brief Discover an adapter at each browser-exposed power preference.
 * @return Number of compatible adapters visible to this WebAssembly instance.
 */
EM_ASYNC_JS(int, NxrDiscoverWebGpu, (), {
    if (Module.nxrTraceGpu?.adapters.length) {
        return Module.nxrTraceGpu.adapters.length;
    }
    const state = {adapters : [], jobs : new Map(), next : 1, error : null};
    state.scoped = async (device, submit) => {
        device.pushErrorScope("internal");
        device.pushErrorScope("validation");
        device.pushErrorScope("out-of-memory");
        let work;
        try {
            work = submit();
        } catch (error) {
            work = Promise.reject(error);
        }
        // Pop before yielding so a later job cannot capture errors in this job's scopes.
        const errors = [device.popErrorScope(), device.popErrorScope(), device.popErrorScope()];
        const [result, errorsFound] = await Promise.all([
            Promise.resolve(work).then(value => ({value}), error => ({error})),
            Promise.all(errors)
        ]);
        const error = errorsFound.find(Boolean) || result.error;
        if (error) throw error;
        return result.value;
    };
    Module.nxrTraceGpu = state;
    if (!globalThis.navigator?.gpu) {
        return 0;
    }
    for (const powerPreference of ["high-performance", "low-power"]) {
        try {
            let featureLevel = "core";
            let adapter = await navigator.gpu.requestAdapter({powerPreference});
            if (!adapter || (adapter.info?.isFallbackAdapter ?? adapter.isFallbackAdapter)) {
                featureLevel = "compatibility";
                adapter = await navigator.gpu.requestAdapter({powerPreference, featureLevel});
            }
            if (!adapter || (adapter.info?.isFallbackAdapter ?? adapter.isFallbackAdapter)) {
                continue;
            }
            const info = adapter.info || {};
            if (!state.adapters.some(item => item.adapter === adapter)) {
                const name = info.description ||
                    [info.vendor, info.architecture].filter(Boolean).join(" ") || "WebGPU adapter";
                state.adapters.push({
                    adapter,
                    powerPreference,
                    featureLevel,
                    name : name + (powerPreference === "high-performance" ? " (high performance)" : " (low power)")
                });
            }
        } catch (_) {
            // Device discovery is optional. The portable CPU remains available.
        }
    }
    return state.adapters.length;
});

/**
 * @brief Read the cached browser adapter count without suspending this call.
 * @return Number of cached adapters.
 */
EM_JS(int, NxrWebGpuCount, (), { return Module.nxrTraceGpu?.adapters.length || 0; });

/**
 * @brief Copy a UTF-8 adapter label into WebAssembly memory.
 * @param index Browser-local adapter index.
 * @param data Output character array.
 * @param size Output buffer capacity including a terminator.
 */
EM_JS(void, NxrWebGpuName, (unsigned index, char* data, unsigned size), {
    const name  = Module.nxrTraceGpu.adapters[index].name;
    const bytes = new TextEncoder().encode(name).subarray(0, size - 1);
    HEAPU8.set(bytes, data);
    HEAPU8[data + bytes.length] = 0;
});

/**
 * @brief Copy the browser's diagnostic from the most recent failed GPU operation.
 * @param data Destination for UTF-8 error text.
 * @param size Maximum text size including the terminator.
 * @return Browser error category for failure classification.
 */
EM_JS(int, NxrWebGpuError, (char* data, unsigned size), {
    const error = Module.nxrTraceGpu?.error;
    const bytes = new TextEncoder().encode(error?.message || "").subarray(0, size - 1);
    HEAPU8.set(bytes, data);
    HEAPU8[data + bytes.length] = 0;
    return error?.code || 0;
});

/**
 * @brief Upload an immutable scene and prepare a cached WebGPU compute pipeline.
 * @param index Browser-local adapter index.
 * @param triangles Packed triangle positions.
 * @param triangleBytes Size of the triangle storage.
 * @param nodes Stackless BVH.
 * @param nodeBytes Size of the node storage.
 * @param shader WGSL source bytes.
 * @param shaderBytes WGSL source length.
 * @param pathData Combined scene storage for a path pipeline.
 * @param pathBytes Size of the path scene, zero for triangle queries.
 * @return Nonzero job handle on success.
 */
EM_ASYNC_JS(
    unsigned,
    NxrCreateWebGpuTrace,
    (unsigned    index,
     const void* triangles,
     unsigned    triangleBytes,
     const void* nodes,
     unsigned    nodeBytes,
     const char* shader,
     unsigned    shaderBytes,
     const void* pathData,
     unsigned    pathBytes),
    {
        const state = Module.nxrTraceGpu;
        if (!state) {
            return 0;
        }
        const slot  = state?.adapters[index];
        state.error = null;
        if (!slot) {
            state.error = {code : 4, message : "Selected WebGPU adapter is unavailable"};
            return 0;
        }
        const buffers = [];
        let deviceState;
        try {
            if (!slot.ready) {
                const ready = (async () => {
                    const adapter = slot.adapter || await navigator.gpu.requestAdapter({
                        powerPreference : slot.powerPreference, featureLevel : slot.featureLevel
                    });
                    if (!adapter || (adapter.info?.isFallbackAdapter ?? adapter.isFallbackAdapter)) {
                        throw new Error("Browser could not reopen the selected GPU adapter");
                    }
                    // WebGPU consumes the adapter. A replacement device requires a fresh adapter.
                    slot.adapter = null;
                    // Allow large scenes to use the adapter's advertised capacity instead of
                    // the WebGPU device's default minimum limits.
                    const requiredLimits = {};
                    for (const name of ["maxBufferSize", "maxStorageBufferBindingSize"]) {
                        const limit = adapter.limits[name];
                        if (Number.isSafeInteger(limit)) requiredLimits[name] = limit;
                    }
                    const device = await adapter.requestDevice({requiredLimits});
                    const deviceState = {device, pipelines : new Map(), loss : null};
                    device.lost.then(info => {
                        deviceState.loss = info.message || "WebGPU device was lost";
                        if (slot.ready === ready) slot.ready = null;
                    });
                    return deviceState;
                })().catch(error => {
                    slot.ready = null;
                    throw error;
                });
                slot.ready = ready;
            }
            deviceState = await slot.ready;
            const {device, pipelines} = deviceState;
            const storageLimit = Math.min(device.limits.maxBufferSize, device.limits.maxStorageBufferBindingSize);
            if (Math.max(triangleBytes, nodeBytes, pathBytes) > storageLimit) {
                state.error = {code : 3, message :
                    "Scene exceeds the WebGPU storage buffer limit of " + storageLimit + " bytes"};
                return 0;
            }
            const entryPoint = pathBytes ? "main" : "TraceRays";
            let pipeline = pipelines.get(entryPoint);
            if (!pipeline) {
                const code = new TextDecoder().decode(HEAPU8.subarray(shader, shader + shaderBytes));
                pipeline = await state.scoped(device, () => {
                    const module = device.createShaderModule({code});
                    return device.createComputePipelineAsync({
                        layout : "auto", compute : {module, entryPoint}
                    });
                });
                pipelines.set(entryPoint, pipeline);
            }
            const upload = (ptr, bytes, stride) => {
                const buffer = device.createBuffer(
                    {size : Math.max(bytes, stride),
                     usage : GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_DST});
                buffers.push(buffer);
                if (bytes) device.queue.writeBuffer(buffer, 0, HEAPU8.subarray(ptr, ptr + bytes));
                return buffer;
            };
            const resources = await state.scoped(device, () => {
                const tree   = upload(nodes, nodeBytes, 32);
                const mesh   = upload(triangles, triangleBytes, 48);
                const scene  = pathBytes ? upload(pathData, pathBytes, 4) : null;
                const params = device.createBuffer(
                    {size : pathBytes ? 48 : 16,
                     usage : GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST});
                buffers.push(params);
                return {tree, mesh, scene, params};
            });
            if (deviceState.loss) throw new Error(deviceState.loss);
            const handle = state.next++;
            state.jobs.set(handle, {deviceState, pipeline, ...resources, capacity : 0});
            return handle;
        } catch (error) {
            state.error = {code : deviceState?.loss ? 1 :
                               error?.constructor?.name === "GPUOutOfMemoryError" ? 2 : 0,
                           message : deviceState?.loss || error?.message || String(error)};
            for (const buffer of buffers) {
                buffer.destroy();
            }
            return 0;
        }
    });

/**
 * @brief Wait for a dispatch while yielding the browser thread and optionally read its output.
 * @param handle Active trace resource handle.
 * @param rays Ray buffer in WebAssembly memory for intersection queries.
 * @param hits Matching intersection or radiance output, or null between path batches.
 * @param count Number of rays or active tile pixels.
 * @param nodeCount Number of BVH nodes.
 * @param dispatch Device path parameters, or null for intersection queries.
 * @return One when the submission and requested readback completed.
 */
EM_ASYNC_JS(
    int,
    NxrDispatchWebGpuTrace,
    (unsigned handle, const void* rays, void* hits, unsigned count, unsigned nodeCount,
     const void* dispatch),
    {
        const state = Module.nxrTraceGpu;
        const job = state.jobs.get(handle);
        state.error = null;
        if (!job) {
            return 0;
        }
        const {deviceState, pipeline} = job;
        const {device} = deviceState;
        if (deviceState.loss) {
            state.error = {code : 1, message : deviceState.loss};
            return 0;
        }
        const integrate = Boolean(job.scene);
        const bytes = count * 16;
        const workgroups = Math.ceil(count / 64);
        const storageLimit = Math.min(device.limits.maxBufferSize, device.limits.maxStorageBufferBindingSize);
        if ((integrate ? bytes : bytes * 2) > storageLimit ||
            workgroups > device.limits.maxComputeWorkgroupsPerDimension) {
            state.error = {code : 3, message : "Batch exceeds WebGPU storage or dispatch limits"};
            return 0;
        }
        const grow = job.capacity < count;
        try {
            await state.scoped(device, () => {
                if (grow) {
                    job.capacity = 0;
                    job.rays?.destroy();
                    job.hits?.destroy();
                    job.read?.destroy();
                    job.rays = integrate ? null : device.createBuffer(
                        {size : count * 32, usage : GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_DST});
                    job.hits = device.createBuffer(
                        {size : count * 16, usage : GPUBufferUsage.STORAGE | GPUBufferUsage.COPY_SRC});
                    job.read = device.createBuffer(
                        {size : count * 16, usage : GPUBufferUsage.MAP_READ | GPUBufferUsage.COPY_DST});
                    job.bind     = device.createBindGroup({
                        layout : pipeline.getBindGroupLayout(0),
                        entries : [ job.scene || job.rays, job.hits, job.tree, job.mesh, job.params ].map(
                            (buffer, binding) => ({binding, resource : {buffer}}))
                    });
                }
                if (integrate) {
                    device.queue.writeBuffer(job.params, 0, HEAPU8.subarray(dispatch, dispatch + 48));
                } else {
                    device.queue.writeBuffer(job.rays, 0, HEAPU8.subarray(rays, rays + count * 32));
                    device.queue.writeBuffer(job.params, 0, new Uint32Array([ count, nodeCount, 0, 0 ]));
                }
                const encoder = device.createCommandEncoder();
                const pass = encoder.beginComputePass();
                pass.setPipeline(pipeline);
                pass.setBindGroup(0, job.bind);
                pass.dispatchWorkgroups(workgroups);
                pass.end();
                if (hits) encoder.copyBufferToBuffer(job.hits, 0, job.read, 0, bytes);
                device.queue.submit([encoder.finish()]);
                return hits ? job.read.mapAsync(GPUMapMode.READ, 0, bytes) : device.queue.onSubmittedWorkDone();
            });
            if (deviceState.loss) throw new Error(deviceState.loss);
            if (hits) HEAPU8.set(new Uint8Array(job.read.getMappedRange(0, bytes)), hits);
            if (grow) job.capacity = count;
            return 1;
        } catch (error) {
            const outOfMemory = error?.constructor?.name === "GPUOutOfMemoryError";
            if (outOfMemory) job.capacity = 0;
            state.error = {code : deviceState.loss ? 1 : outOfMemory ? 2 : 0,
                           message : deviceState.loss || error?.message || String(error)};
            return 0;
        } finally {
            if (job.read?.mapState === "mapped") job.read.unmap();
        }
    });

/**
 * @brief Retire only the storage private to a WebGPU trace job.
 * @param handle Active job handle.
 */
EM_JS(void, NxrDestroyWebGpuTrace, (unsigned handle), {
    const jobs = Module.nxrTraceGpu.jobs;
    const job  = jobs.get(handle);
    if (job) {
        for (const buffer of [job.rays, job.hits, job.read, job.tree, job.mesh, job.scene, job.params]) {
            buffer?.destroy();
        }
        jobs.delete(handle);
    }
});

// clang-format on

/**
 * @brief Translate a browser error into the tracer's portable device categories.
 * @param operation Operation that failed.
 * @throws TraceException Always.
 */
[[noreturn]] void FailWebGpu(const char* operation) {
    char       message[1024]{};
    const auto status = NxrWebGpuError(message, sizeof(message));
    const auto code   = status == 1   ? TraceError::DEVICE_LOST
                        : status == 2 ? TraceError::OUT_OF_MEMORY
                        : status == 3 ? TraceError::RESOURCE_LIMIT
                        : status == 4 ? TraceError::DEVICE_UNAVAILABLE
                                      : TraceError::DEVICE_FAILURE;
    throw TraceException{code, *message ? std::string{operation} + ": " + message : operation};
}

/**
 * @brief RAII ownership for a browser WebGPU batch intersector.
 */
class WebGpuTraceDevice final {
public:

    /**
     * @brief Create a query intersector on the chosen browser adapter.
     * @param primitives Stable world-space triangles.
     * @param nodes Threaded software BVH.
     * @param index Device index from the cached WebGPU inventory.
     * @param pathScene Optional prepacked inputs for shader integration.
     */
    WebGpuTraceDevice(
        std::span<const TracePrimitive> primitives,
        std::span<const TraceNode>      nodes,
        unsigned                        index,
        const TraceDeviceScene*         pathScene = nullptr)
        : nodes_(static_cast<unsigned>(nodes.size())) {
        if (index >= static_cast<unsigned>(NxrWebGpuCount())) {
            throw TraceException{
                TraceError::DEVICE_UNAVAILABLE, "Requested WebGPU adapter is unavailable"};
        }
        if (primitives.empty() && !pathScene) {
            return;
        }
        if (primitives.size_bytes() > UINT32_MAX || nodes.size_bytes() > UINT32_MAX) {
            throw std::length_error("WebGPU trace storage exceeds WebAssembly address space");
        }
        std::vector<std::byte> storage;
        if (pathScene) {
            storage.resize(PackTraceDeviceStorage(*pathScene));
            PackTraceDeviceStorage(*pathScene, storage);
        }
        const std::string_view shader = pathScene ? kWebGpuPathShader : kWebGpuTraceShader;
        handle_                       = NxrCreateWebGpuTrace(
            index,
            primitives.data(),
            static_cast<unsigned>(primitives.size_bytes()),
            nodes.data(),
            static_cast<unsigned>(nodes.size_bytes()),
            shader.data(),
            static_cast<unsigned>(shader.size()),
            storage.data(),
            static_cast<unsigned>(storage.size()));
        if (!handle_) {
            FailWebGpu("Create WebGPU trace resources");
        }
    }

    /**
     * @brief Release the scene and batch buffers after the current query has completed.
     */
    ~WebGpuTraceDevice() {
        if (handle_) {
            NxrDestroyWebGpuTrace(handle_);
        }
    }

    /**
     * @brief Dispatch and read nearest-hit results in the same order as the input rays.
     * @param rays Input batch.
     * @param hits Output batch.
     */
    void Query(std::span<const TraceRay> rays, std::span<TraceHit> hits) {
        if (!handle_) {
            std::ranges::fill(hits, TraceHit{});
            return;
        }
        if (!NxrDispatchWebGpuTrace(
                handle_,
                rays.data(),
                hits.data(),
                static_cast<unsigned>(rays.size()),
                nodes_,
                nullptr)) {
            FailWebGpu("Run WebGPU trace queries");
        }
    }

    /**
     * @brief Integrate a bounded tile and yield while the browser maps its final sample sums.
     * @param firstPixel Offset of the tile in the full frame.
     * @param extent Cropped tile size.
     * @param first Initial sample.
     * @param end Exclusive sample index.
     * @param pixels Full-frame accumulation.
     * @param frame Frame dimensions, seed and bounce limit.
     * @param lights Number of eligible lights.
     * @param features Scene feature mask for path branching.
     * @param work Adaptive submission budget measured by the browser device.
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
        const auto count = static_cast<unsigned>(extent.width_) * extent.height_;
        tile_.resize(count);
        // The cooperative scheduler fits up to four samples in one slice. Very small
        // budgets may require multiple submissions even for a single pixel.
        RunTraceGpuBatches(work, count, first, end, stop, [&](unsigned sample, unsigned batch) {
            const auto                      last = sample + batch == end;
            const std::array<glm::uvec4, 3> dispatch{
                frame,
                glm::uvec4{static_cast<unsigned>(firstPixel), extent.width_,  count,                                       nodes_},
                glm::uvec4{                           sample,         batch, lights, (features << 1u) | unsigned(sample == first)}
            };
            if (!NxrDispatchWebGpuTrace(
                    handle_,
                    nullptr,
                    last ? tile_.data() : nullptr,
                    count,
                    nodes_,
                    dispatch.data())) {
                FailWebGpu("Run WebGPU path integration");
            }
            if (last && !stop.stop_requested()) {
                AccumulateTraceDeviceTile(firstPixel, extent, frame.x, tile_.data(), pixels);
            }
        });
    }

private:

    /**
     * @brief Browser resource handle and software acceleration node count.
     */
    unsigned               handle_{}, nodes_{};
    std::vector<glm::vec4> tile_;
};

}  // namespace

/**
 * @brief Initialize the browser adapter inventory from an Asyncify-enabled event-loop call.
 */
void InitializeWebGpuTraceDevices() {
    (void)NxrDiscoverWebGpu();
}

/**
 * @brief List adapters cached by the most recent browser probe.
 * @return Browser-permitted metadata, in preference order.
 */
std::vector<TraceDeviceInfo> ListWebGpuTraceDevices() {
    std::vector<TraceDeviceInfo> devices;
    const auto                   count = static_cast<unsigned>(NxrWebGpuCount());
    for (unsigned index = 0; index < count; ++index) {
        char name[256]{};
        NxrWebGpuName(index, name, sizeof(name));
        devices.push_back({TraceBackend::WEBGPU_COMPUTE, index, name, TraceDeviceType::UNKNOWN});
    }
    return devices;
}

/**
 * @brief Create the cooperative WebGPU query adapter.
 * @param primitives Scene triangles.
 * @param nodes Software acceleration tree.
 * @param index Selected browser-local adapter index.
 * @return Batch function retaining its browser buffers until job completion.
 */
TraceQueries MakeWebGpuTracer(
    std::span<const TracePrimitive> primitives,
    std::span<const TraceNode>      nodes,
    unsigned                        index) {
    auto device = std::make_shared<WebGpuTraceDevice>(primitives, nodes, index);
    return [device = std::move(device)](std::span<const TraceRay> rays, std::span<TraceHit> hits) {
        device->Query(rays, hits);
    };
}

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
    auto device = std::make_shared<WebGpuTraceDevice>(primitives, nodes, index, &packed);
    return {
        .dispatch_ = [device = std::move(device),
                      frame =
                          glm::uvec4{
                              options.size_.width_,
                              options.size_.height_,
                              options.seed_,
                              options.max_bounces_},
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
        }};
}

}  // namespace XOS::Nerion::Detail
