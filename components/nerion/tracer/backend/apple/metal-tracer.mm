/**
 * @file metal-tracer.mm
 * @brief Execute batched software or native triangle intersections through Metal.
 */

#include "../../trace-device.h"
#include "../../trace-device-scene.h"
#include "../../trace-exception.h"
#include "../../trace-gpu-work.h"
#include <trace-shader-sources.h>

#include <algorithm>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <string>

#include <TargetConditionals.h>

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Surface a Metal command failure after completion has made buffers CPU-visible.
 * @param command Retained Metal command buffer with a submitted batch.
 * @throws std::runtime_error If execution failed.
 */
void FinishMetalCommand(id<MTLCommandBuffer> command) {
    [command commit];
    [command waitUntilCompleted];
    if (command.status != MTLCommandBufferStatusCompleted) {
        const auto error = command.error;
        auto       code  = TraceError::DEVICE_FAILURE;
        if ([error.domain isEqualToString:MTLCommandBufferErrorDomain]) {
            if (error.code == MTLCommandBufferErrorOutOfMemory) {
                code = TraceError::OUT_OF_MEMORY;
            } else if (error.code == MTLCommandBufferErrorAccessRevoked) {
                code = TraceError::DEVICE_LOST;
            }
#if TARGET_OS_OSX
            if (error.code == MTLCommandBufferErrorDeviceRemoved) {
                code = TraceError::DEVICE_LOST;
            }
#endif
        }
        const char* message = error.localizedDescription.UTF8String;
        throw TraceException{code, message ? message : "Metal trace command failed"};
    }
}

/**
 * @brief Allocate a Metal shared buffer or report resource exhaustion.
 * @param device Metal device that will access the buffer.
 * @param bytes Logical size, which can be zero for an empty binding.
 * @return ARC-owned host-visible buffer.
 * @throws std::runtime_error If the device cannot allocate the requested storage.
 */
id<MTLBuffer> NewSharedBuffer(id<MTLDevice> device, std::size_t bytes) {
    auto buffer = [device newBufferWithLength:std::max(bytes, std::size_t{16})
                                      options:MTLResourceStorageModeShared];
    if (!buffer) {
        throw TraceException{TraceError::OUT_OF_MEMORY, "Cannot allocate Metal trace buffer"};
    }
    return buffer;
}

/**
 * @brief Copy immutable path inputs once into GPU-visible storage.
 * @tparam Value Packed shader record element.
 * @param device Destination adapter.
 * @param values Contiguous input elements.
 * @return Buffer compatible with Metal's storage bindings.
 */
template <class Value, std::size_t Extent>
id<MTLBuffer> UploadPathInput(id<MTLDevice> device, std::span<const Value, Extent> values) {
    const auto buffer = NewSharedBuffer(device, values.size_bytes());
    if (!values.empty()) {
        std::memcpy(buffer.contents, values.data(), values.size_bytes());
    }
    return buffer;
}

/**
 * @brief Upload the immutable environment or sky atlas in its original texel encoding.
 * @param device Destination adapter.
 * @param atlas Linear half-float or RGBM source, with a dummy texture for absent input.
 * @return Texture binding retained for the path integration job.
 */
id<MTLTexture> UploadPathAtlas(id<MTLDevice> device, const Texture* atlas) {
    const auto size = atlas ? atlas->GetImage().size_ : PixelSize{1, 1};
    const auto half = atlas && atlas->IsRgba16f();
    const auto descriptor =
        [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:half ? MTLPixelFormatRGBA16Float
                                                                      : MTLPixelFormatRGBA8Unorm
                                                           width:size.width_
                                                          height:size.height_
                                                       mipmapped:NO];
    descriptor.usage       = MTLTextureUsageShaderRead;
    descriptor.storageMode = MTLStorageModeShared;
#if TARGET_OS_OSX
    if (@available(macOS 10.15, *)) {
        if (!device.hasUnifiedMemory) {
            descriptor.storageMode = MTLStorageModeManaged;
        }
    } else {
        descriptor.storageMode = MTLStorageModeManaged;
    }
#endif
    const auto texture = [device newTextureWithDescriptor:descriptor];
    if (!texture) {
        throw std::runtime_error("Cannot allocate Metal path environment atlas");
    }
    const std::uint32_t empty{};
    const void* pixels = atlas ? static_cast<const void*>(atlas->PixelBytes().data()) : &empty;
    [texture replaceRegion:MTLRegionMake2D(0, 0, size.width_, size.height_)
               mipmapLevel:0
                 withBytes:pixels
               bytesPerRow:static_cast<std::size_t>(size.width_) * (half ? 8u : 4u)];
    return texture;
}

/**
 * @brief Read the platform's Metal devices in their enumeration order.
 * @return ARC-owned adapter list.
 */
NSArray<id<MTLDevice>>* MetalTraceDevices() {
#if TARGET_OS_OSX
    return MTLCopyAllDevices();
#else
    const auto device = MTLCreateSystemDefaultDevice();
    return device ? @[ device ] : @[];
#endif
}

/**
 * @brief Check for the accelerated Apple triangle traversal tier.
 * @param device Candidate Metal device.
 * @return True if the hardware intersector and minimum Metal shading language are available.
 */
bool HasNativeMetalTrace(id<MTLDevice> device) {
    if (@available(macOS 11.0, iOS 14.0, tvOS 16.0, visionOS 1.0, *)) {
        return device.supportsRaytracing;
    }
    return false;
}

/**
 * @brief Identify Apple GPU families with a dedicated ray-tracing intersector.
 * @param device Candidate Metal adapter.
 * @return True for hardware ray tracing.
 */
bool HasHardwareMetalTrace(id<MTLDevice> device) {
    if (@available(macOS 14.0, iOS 17.0, tvOS 17.0, visionOS 1.0, *)) {
        return device.supportsRaytracing && [device supportsFamily:MTLGPUFamilyApple9];
    }
    return false;
}

/**
 * @brief Reuse immutable Metal pipelines across jobs on the same device.
 * @param device Selected Metal device.
 * @param native Whether to compile the hardware traversal entry.
 * @param pathFeatures Optional scene features for the device path specialization.
 * @return ARC-owned pipeline retained by both the cache and the job.
 */
id<MTLComputePipelineState>
MetalTracePipeline(id<MTLDevice> device, bool native, std::optional<unsigned> pathFeatures) {
    static std::mutex mutex;
    static auto*      cache =
        [NSMutableDictionary<NSArray<NSNumber*>*, id<MTLComputePipelineState>> new];
    const auto             variant = pathFeatures ? *pathFeatures + 1 : 0;
    const auto             key     = @[ @(device.registryID), @(native), @(variant) ];
    const std::scoped_lock lock{mutex};
    if (const auto pipeline = cache[key]) {
        return pipeline;
    }
    NSError*    error = nil;
    std::string code  = native ? kMetalRayTracingSource : kMetalComputeSource;
    if (pathFeatures) {
        code += native ? "\n#define NXR_TRACE_NATIVE 1\n" : "\n#define NXR_TRACE_NATIVE 0\n";
        const auto feature = [&](const char* name, unsigned mask) {
            code += "#define ";
            code += name;
            code += (*pathFeatures & mask) != 0 ? " 1\n" : " 0\n";
        };
        feature("NXR_PATH_TRANSMISSION", TraceDeviceScene::transmission_feature_);
        feature("NXR_PATH_ENVIRONMENT", TraceDeviceScene::environment_feature_);
        feature("NXR_PATH_SKY", TraceDeviceScene::sky_feature_);
        feature("NXR_PATH_RECT_LIGHT", TraceDeviceScene::rect_light_feature_);
        code += kMetalPathSource;
    }
    const auto source  = [NSString stringWithUTF8String:code.c_str()];
    const auto options = [MTLCompileOptions new];
    if (@available(macOS 15.0, iOS 18.0, tvOS 18.0, visionOS 2.0, *)) {
        options.mathMode = MTLMathModeSafe;
    } else {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    }
    if (native) {
        if (@available(macOS 11.0, iOS 14.0, tvOS 16.0, visionOS 1.0, *)) {
            options.languageVersion = MTLLanguageVersion2_3;
        }
        if (HasHardwareMetalTrace(device)) {
            if (@available(macOS 14.0, iOS 17.0, tvOS 17.0, visionOS 1.0, *)) {
                options.languageVersion = MTLLanguageVersion3_1;
            }
        }
    }
    const auto library = [device newLibraryWithSource:source options:options error:&error];
    if (!library) {
        const char* detail = error.localizedDescription.UTF8String;
        throw std::runtime_error(detail ? detail : "Cannot compile Metal trace shader");
    }
    const auto function =
        [library newFunctionWithName:pathFeatures ? @"IntegratePaths" : @"TraceRays"];
    const auto pipeline = [device newComputePipelineStateWithFunction:function error:&error];
    if (!pipeline) {
        const char* detail = error.localizedDescription.UTF8String;
        throw std::runtime_error(detail ? detail : "Cannot create Metal trace pipeline");
    }
    // Bound retention when devices are hot-plugged repeatedly.
    if (cache.count >= 24) {
        [cache removeAllObjects];
    }
    cache[key] = pipeline;
    return pipeline;
}

/**
 * @brief Retain all resources for one Metal query submission stream.
 */
class MetalTraceDevice final {
public:

    /**
     * @brief Compile the query pipeline and prepare immutable input buffers.
     * @param primitives Triangles in submission order.
     * @param nodes BVH nodes for software traversal.
     * @param native Require an accelerated Metal GPU when true.
     * @param deviceIndex Index of the device in the Metal runtime inventory.
     * @param pathFeatures Optional scene features for the device path specialization.
     * @throws std::runtime_error If no eligible device or pipeline can be created.
     */
    MetalTraceDevice(
        std::span<const TracePrimitive> primitives,
        std::span<const TraceNode>      nodes,
        bool                            native,
        unsigned                        deviceIndex,
        std::optional<unsigned>         pathFeatures = {})
        : native_(native),
          empty_(primitives.empty()),
          node_count_(static_cast<std::uint32_t>(nodes.size())) {
        const auto devices = MetalTraceDevices();
        if (deviceIndex >= devices.count) {
            throw std::runtime_error("Requested Metal GPU is unavailable");
        }
        device_ = devices[deviceIndex];
        if (native_ && !HasNativeMetalTrace(device_)) {
            throw TraceException{
                TraceError::DEVICE_UNAVAILABLE,
                "Metal acceleration structures are unavailable on the selected GPU"};
        }
        if (empty_ && !pathFeatures) {
            return;
        }
        queue_ = [device_ newCommandQueue];
        if (!queue_) {
            throw std::runtime_error("Cannot create Metal trace command queue");
        }
        pipeline_ = MetalTracePipeline(device_, native_, pathFeatures);
        const TracePrimitive dummy{};
        const auto geometry = empty_ ? std::span<const TracePrimitive>{&dummy, 1} : primitives;
        primitives_         = NewSharedBuffer(device_, geometry.size_bytes());
        std::memcpy(primitives_.contents, geometry.data(), geometry.size_bytes());
        if (native_) {
            if (@available(macOS 11.0, iOS 14.0, tvOS 16.0, visionOS 1.0, *)) {
                BuildAcceleration(geometry.size());
            }
        } else {
            nodes_ = NewSharedBuffer(device_, nodes.size_bytes());
            if (!nodes.empty()) {
                std::memcpy(nodes_.contents, nodes.data(), nodes.size_bytes());
            }
        }
    }

    /**
     * @brief Encode one completed batch using the retained native pipeline.
     * @param rays Input query array.
     * @param hits Output result array matching the input length.
     * @throws std::runtime_error If submission or execution fails.
     */
    void Query(std::span<const TraceRay> rays, std::span<TraceHit> hits) {
        if (empty_) {
            std::ranges::fill(hits, TraceHit{});
            return;
        }
        @autoreleasepool {
            if (rays_.length < rays.size_bytes()) {
                rays_ = NewSharedBuffer(device_, rays.size_bytes());
                hits_ = NewSharedBuffer(device_, hits.size_bytes());
            }
            std::memcpy(rays_.contents, rays.data(), rays.size_bytes());
            const auto command = [queue_ commandBuffer];
            const auto encoder = [command computeCommandEncoder];
            if (!encoder) {
                throw std::runtime_error("Cannot create Metal trace encoder");
            }
            [encoder setComputePipelineState:pipeline_];
            [encoder setBuffer:rays_ offset:0 atIndex:0];
            [encoder setBuffer:hits_ offset:0 atIndex:1];
            BindAcceleration(encoder);
            if (!native_) {
                [encoder setBytes:&node_count_ length:sizeof(node_count_) atIndex:4];
            }
            const auto groupSize = std::min<NSUInteger>(
                pipeline_.threadExecutionWidth * 4, pipeline_.maxTotalThreadsPerThreadgroup);
            const auto count = static_cast<std::uint32_t>(rays.size());
            [encoder setBytes:&count length:sizeof(count) atIndex:5];
            [encoder dispatchThreadgroups:MTLSizeMake((count + groupSize - 1) / groupSize, 1, 1)
                    threadsPerThreadgroup:MTLSizeMake(groupSize, 1, 1)];
            [encoder endEncoding];
            FinishMetalCommand(command);
            std::memcpy(hits.data(), hits_.contents, hits.size_bytes());
        }
    }

    /**
     * @brief Transfer the inputs of the GPU integrator once when opening a render job.
     * @param scene Packed attributes, material records and lighting.
     * @param options Frame size, sample seed and dispatch work limit.
     */
    void UploadPathScene(const TraceDeviceScene& scene, const TraceOptions& options) {
        view_            = UploadPathInput(device_, std::span{scene.view_});
        vertices_        = UploadPathInput(device_, std::span{scene.vertices_});
        faces_           = UploadPathInput(device_, std::span{scene.faces_});
        materials_       = UploadPathInput(device_, std::span{scene.materials_});
        lighting_        = UploadPathInput(device_, std::span{scene.lighting_});
        environment_cdf_ = UploadPathInput(device_, std::span{scene.environment_cdf_});
        environment_     = UploadPathAtlas(device_, scene.environment_.get());
        sky_             = UploadPathAtlas(device_, scene.sky_.get());
        frame_ = {options.size_.width_, options.size_.height_, options.seed_, options.max_bounces_};
        light_count_ = scene.light_count_;
    }

    /**
     * @brief Integrate all samples for one tile with one host readback of its accumulated color.
     * @param firstPixel Offset in the full image.
     * @param extent Cropped tile dimensions.
     * @param first Initial sample index.
     * @param end Exclusive sample index.
     * @param pixels Full-frame premultiplied sample sums.
     * @param work Adaptive path budget for this device job.
     * @param stop Cancellation checked at each bounded dispatch.
     */
    void IntegrateTile(
        std::size_t      firstPixel,
        PixelSize        extent,
        unsigned         first,
        unsigned         end,
        std::span<Color> pixels,
        TraceGpuWork&    work,
        TraceStopToken   stop) {
        @autoreleasepool {
            const auto count = static_cast<unsigned>(extent.width_) * extent.height_;
            const auto bytes = count * sizeof(glm::vec4);
            if (tile_pixels_.length < bytes) {
                tile_pixels_ = NewSharedBuffer(device_, bytes);
            }
            const auto groupSize = std::min<NSUInteger>(
                pipeline_.threadExecutionWidth * 4, pipeline_.maxTotalThreadsPerThreadgroup);
            RunTraceGpuBatches(work, count, first, end, stop, [&](unsigned sample, unsigned batch) {
                const std::array<glm::uvec4, 3> dispatch{
                    frame_,
                    glm::uvec4{
                               static_cast<unsigned>(firstPixel), extent.width_,        count,               node_count_},
                    glm::uvec4{                           sample,         batch, light_count_, unsigned(sample == first)}
                };
                const auto command = [queue_ commandBuffer];
                const auto encoder = [command computeCommandEncoder];
                if (!encoder) {
                    throw std::runtime_error("Cannot create Metal path encoder");
                }
                [encoder setComputePipelineState:pipeline_];
                [encoder setBuffer:tile_pixels_ offset:0 atIndex:0];
                [encoder setBuffer:view_ offset:0 atIndex:1];
                BindAcceleration(encoder);
                [encoder setBytes:dispatch.data() length:sizeof(dispatch) atIndex:4];
                [encoder setBuffer:vertices_ offset:0 atIndex:5];
                [encoder setBuffer:faces_ offset:0 atIndex:6];
                [encoder setBuffer:materials_ offset:0 atIndex:7];
                [encoder setBuffer:lighting_ offset:0 atIndex:8];
                [encoder setBuffer:environment_cdf_ offset:0 atIndex:9];
                [encoder setTexture:environment_ atIndex:0];
                [encoder setTexture:sky_ atIndex:1];
                [encoder dispatchThreadgroups:MTLSizeMake((count + groupSize - 1) / groupSize, 1, 1)
                        threadsPerThreadgroup:MTLSizeMake(groupSize, 1, 1)];
                [encoder endEncoding];
                FinishMetalCommand(command);
            });
            if (stop.stop_requested()) {
                return;
            }
            AccumulateTraceDeviceTile(
                firstPixel,
                extent,
                frame_.x,
                static_cast<const glm::vec4*>(tile_pixels_.contents),
                pixels);
        }
    }

private:

    /**
     * @brief Bind either the hardware structure or the software BVH and its triangles.
     * @param encoder Active query or path integration encoder.
     */
    void BindAcceleration(id<MTLComputeCommandEncoder> encoder) {
        if (native_) {
            if (@available(macOS 11.0, iOS 14.0, tvOS 16.0, visionOS 1.0, *)) {
                [encoder setAccelerationStructure:structure_ atBufferIndex:2];
            }
        } else {
            [encoder setBuffer:nodes_ offset:0 atIndex:2];
            [encoder setBuffer:primitives_ offset:0 atIndex:3];
        }
    }

    /**
     * @brief Build a single native triangle acceleration structure in submission order.
     * @param count Number of triangles in the retained position buffer.
     * @throws std::runtime_error If resource allocation or the build command fails.
     */
    API_AVAILABLE(macos(11.0), ios(14.0), tvos(16.0), visionos(1.0))

    void BuildAcceleration(std::size_t count) {
        const auto geometry    = [MTLAccelerationStructureTriangleGeometryDescriptor descriptor];
        geometry.vertexBuffer  = primitives_;
        geometry.vertexStride  = 16;
        geometry.triangleCount = count;
        geometry.opaque        = YES;
        const auto descriptor  = [MTLPrimitiveAccelerationStructureDescriptor descriptor];
        descriptor.geometryDescriptors = @[ geometry ];
        const auto sizes = [device_ accelerationStructureSizesWithDescriptor:descriptor];
        structure_ = [device_ newAccelerationStructureWithSize:sizes.accelerationStructureSize];
        const auto scratch = [device_ newBufferWithLength:sizes.buildScratchBufferSize
                                                  options:MTLResourceStorageModePrivate];
        const auto command = [queue_ commandBuffer];
        const auto encoder = [command accelerationStructureCommandEncoder];
        if (!structure_ || !scratch || !encoder) {
            throw std::runtime_error("Cannot allocate Metal acceleration structure");
        }
        [encoder buildAccelerationStructure:structure_
                                 descriptor:descriptor
                              scratchBuffer:scratch
                        scratchBufferOffset:0];
        [encoder endEncoding];
        FinishMetalCommand(command);
        primitives_ = nil;
    }

    /**
     * @brief ARC-retained device and queue, pipeline and optional native acceleration structure.
     */
    id<MTLDevice>                device_;
    id<MTLCommandQueue>          queue_;
    id<MTLComputePipelineState>  pipeline_;
    id<MTLAccelerationStructure> structure_;

    /**
     * @brief Immutable software scene buffers and reused host-visible query storage.
     */
    id<MTLBuffer> primitives_, nodes_, rays_, hits_;

    /**
     * @brief Path integration input buffers, reusable tile accumulation and dispatch constants.
     */
    id<MTLBuffer>  view_, vertices_, faces_, materials_, lighting_, tile_pixels_, environment_cdf_;
    id<MTLTexture> environment_, sky_;
    glm::uvec4     frame_{};
    unsigned       light_count_{};

    /**
     * @brief Device traversal mode, empty-scene fast path and active software node count.
     */
    bool          native_, empty_;
    std::uint32_t node_count_;
};

}  // namespace

/**
 * @brief Create an ARC-managed Metal batch intersector.
 * @param primitives World-space triangles retained in device resources.
 * @param nodes Software BVH nodes.
 * @param native Whether to use the fixed-function triangle intersector.
 * @param deviceIndex Index from the Metal runtime inventory.
 * @return Callable owning the device and pipeline through its shared state.
 */
TraceQueries MakeMetalTracer(
    std::span<const TracePrimitive> primitives,
    std::span<const TraceNode>      nodes,
    bool                            native,
    unsigned                        deviceIndex) {
    @autoreleasepool {
        auto device = std::make_shared<MetalTraceDevice>(primitives, nodes, native, deviceIndex);
        return
            [device = std::move(device)](std::span<const TraceRay> rays, std::span<TraceHit> hits) {
                device->Query(rays, hits);
            };
    }
}

TraceTileRenderer MakeMetalPathTracer(
    std::span<const TracePrimitive> primitives,
    const TraceDeviceScene&         packed,
    const TraceOptions&             options,
    std::span<const TraceNode>      nodes,
    bool                            native,
    unsigned                        deviceIndex,
    TraceStopToken                  stop) {
    if (stop.stop_requested()) {
        return {};
    }
    @autoreleasepool {
        auto renderer = std::make_shared<MetalTraceDevice>(
            primitives, nodes, native, deviceIndex, packed.shader_features_);
        renderer->UploadPathScene(packed, options);
        return [renderer = std::move(renderer)](
                   std::size_t      pixel,
                   PixelSize        extent,
                   unsigned         first,
                   unsigned         end,
                   std::span<Color> sums,
                   TraceGpuWork&    work,
                   TraceStopToken   token) {
            renderer->IntegrateTile(pixel, extent, first, end, sums, work, token);
        };
    }
}

/**
 * @brief Report Metal adapter names and types without compiling a render pipeline.
 * @param native Whether to require Metal acceleration-structure support.
 * @return Compatible adapters and their runtime-local indices.
 */
std::vector<TraceDeviceInfo> ListMetalTraceDevices(bool native) {
    @autoreleasepool {
        const auto                   devices = MetalTraceDevices();
        std::vector<TraceDeviceInfo> result;
        for (NSUInteger index = 0; index < devices.count; ++index) {
            const auto device = devices[index];
            if (native && !HasNativeMetalTrace(device)) {
                continue;
            }
            auto type = TraceDeviceType::INTEGRATED_GPU;
#if TARGET_OS_OSX
            if (@available(macOS 10.15, *)) {
                type = device.hasUnifiedMemory ? TraceDeviceType::INTEGRATED_GPU
                                               : TraceDeviceType::DISCRETE_GPU;
            } else if (!device.lowPower) {
                type = TraceDeviceType::DISCRETE_GPU;
            }
#endif
            const auto name = device.name.UTF8String;
            result.push_back(
                {.backend_ = native ? TraceBackend::METAL_RAY_TRACING : TraceBackend::METAL_COMPUTE,
                 .index_   = static_cast<unsigned>(index),
                 .name_    = name ? name : "Metal GPU",
                 .type_    = type,
                 .hardware_ray_tracing_ = HasHardwareMetalTrace(device)});
        }
        return result;
    }
}

}  // namespace XOS::Nerion::Detail
