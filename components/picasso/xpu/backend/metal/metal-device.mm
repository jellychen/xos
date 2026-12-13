/**
 * @file metal-device.mm
 * @brief Persistent Metal render targets and triple-buffered strip submissions.
 */

#include "metal-device.h"
#include "metal-layer.h"
#include "../pipeline-store.h"
#include "shader/effects.h"
#include "shader/paint.h"
#include "shader/gradient.h"
#include "../../core/paint-source.h"
#include "../../platform/metal-context.h"
#include "shader/solid.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <stdexcept>

#import <Metal/Metal.h>

namespace XOS::Picasso::Xpu::Detail {

namespace {

/**
 * @brief Wait before reusing an upload or reading shared memory.
 * @param command Submitted buffer or nil for an unused slot.
 * @throws std::runtime_error If execution failed.
 */
void Finish(id<MTLCommandBuffer> command) {
    if (command && command.status != MTLCommandBufferStatusCompleted) {
        [command waitUntilCompleted];
        if (command.status != MTLCommandBufferStatusCompleted) {
            throw std::runtime_error(
                command.error.localizedDescription.UTF8String ?: "Metal submission failed");
        }
    }
}

/**
 * @brief ARC retains each shared allocation and the last submission that may read it.
 */
struct Upload {
    /**
     * @brief CPU-visible instance storage.
     */
    id<MTLBuffer> buffer_ = nil;

    /**
     * @brief Packed source rows protected by the same command fence as the vertices.
     */
    id<MTLBuffer> pixels_ = nil;

    /**
     * @brief Independent color stops or pattern pixels when sampling a mask.
     */
    id<MTLBuffer> brush_ = nil;

    /**
     * @brief Fence protecting writes by the CPU.
     */
    id<MTLCommandBuffer> command_ = nil;
};

/**
 * @brief Prepare a fenced read-only bitmap or stop table without evaluating the paint.
 * @param gpu Owning device for any new upload storage.
 * @param buffer Reusable slot whose previous command has completed.
 * @param paint Optional programmable source description.
 * @param bitmap Premultiplied samples for a bitmap, null for an analytic brush.
 * @throws std::runtime_error When the device cannot allocate the upload.
 */
void UploadSource(
    id<MTLDevice>           gpu,
    id<MTLBuffer> __strong& buffer,
    const PaintSource*      paint,
    const Image*            bitmap) {
    if (paint && paint->mode_[0] <= PaintSource::CONIC) {
        /*
         * Solid colors and analytic gradients have no raster tile. Upload
         * sorted stop pairs followed by the low part of each position. The
         * ordinary binary search still reads only eight bytes per stop.
         */
        const auto stops = paint->stops_;
        const auto size  = std::max<std::size_t>(8, 12 * stops.size());
        if (buffer.length < size) {
            buffer = [gpu newBufferWithLength:size options:MTLResourceStorageModeShared];
            if (!buffer) {
                throw std::runtime_error("Metal gradient upload allocation failed");
            }
        }
        auto* records   = static_cast<std::uint32_t*>(buffer.contents);
        auto* residuals = records + stops.size() * 2;
        for (const auto& stop : stops) {
            const auto offset = float(stop.offset_);
            *residuals++      = std::bit_cast<std::uint32_t>(float(stop.offset_ - offset));
            *records++        = std::bit_cast<std::uint32_t>(offset);
            *records++        = stop.color_;
        }
    } else {
        const auto& image    = *bitmap;
        const auto  rowBytes = std::size_t(image.Width()) * sizeof(std::uint32_t);
        const auto  size     = rowBytes * image.Height();
        if (buffer.length < size) {
            buffer = [gpu newBufferWithLength:size options:MTLResourceStorageModeShared];
            if (!buffer) {
                throw std::runtime_error("Metal source upload allocation failed");
            }
        }
        auto* destination = static_cast<std::byte*>(buffer.contents);
        if (image.StridePixels() == std::size_t(image.Width())) {
            std::memcpy(destination, image.Pixels().data(), size);
        } else {
            for (int y = 0; y < image.Height(); ++y) {
                std::memcpy(destination + y * rowBytes, image.Row(y).data(), rowBytes);
            }
        }
    }
}

/**
 * @brief One Metal queue, immutable pipeline and private color attachments per canvas.
 */
class MetalDevice final : public Device {
public:

    /**
     * @brief Create the target and compile shaders outside the frame loop.
     * @param width Physical width.
     * @param height Physical height.
     * @param host Optional external device and queue.
     * @throws std::runtime_error For incompatible hardware or allocation failure.
     */
    MetalDevice(int width, int height, const HostContext& host);

    /**
     * @brief Report the native backend.
     * @return Metal.
     */
    [[nodiscard]] Backend GetBackend() const noexcept override {
        return Backend::METAL;
    }

    /**
     * @brief Query availability of ordered programmable framebuffer fetch.
     * @return True if paint and destination blending are supported by the tile shader.
     */
    [[nodiscard]] bool SupportsPaint() const noexcept override {
        return states_->paint_ != nil;
    }

    /**
     * @brief Commit one asynchronous pass.
     * @param bands Borrowed strips.
     * @param clear Initial color or load on absence.
     * @param replace Write source pixels directly instead of blending over the target.
     * @throws std::runtime_error On encoding failure.
     */
    void Submit(std::span<const Instance> bands, std::optional<std::uint32_t> clear, bool replace)
        override;

    /**
     * @brief Create a single-sample private attachment sharing the submission queue.
     * @param width Positive crop width.
     * @param height Positive crop height.
     * @return Owned layer with independent uploads and geometry caches.
     * @throws std::runtime_error If Metal cannot allocate the target.
     */
    [[nodiscard]] std::unique_ptr<Device> CreateLayer(int width, int height) override {
        return std::make_unique<MetalDevice>(width, height, *this);
    }

    /**
     * @brief Reuse immutable pipeline states and queue-ordered effect scratch.
     * @param width Positive attachment width.
     * @param height Positive attachment height.
     * @param parent Device on the same graphics queue.
     * @throws std::runtime_error On target allocation failure.
     */
    MetalDevice(int width, int height, const MetalDevice& parent);

    /**
     * @brief Bind geometry once for a batch of translated paths.
     * @param mesh Shared strip stream.
     * @param placements Clip translations and colors, empty for direct strips.
     * @param clear Replacement ARGB or load on absence.
     * @param replace Write source pixels directly instead of blending over the target.
     * @param source Optional pixel source for the current draw.
     * @return True after committing the pass.
     * @throws std::runtime_error On encoding failure.
     */
    bool SubmitMesh(
        std::span<const Instance>    mesh,
        std::span<const Placement>   placements,
        std::optional<std::uint32_t> clear,
        bool                         replace,
        const PixelSource*           source) override;

    /**
     * @brief Check every outstanding frame for errors.
     * @throws std::runtime_error On queue failure.
     */
    void Wait() override;

    /**
     * @brief Blit into shared storage before CPU access.
     * @param image Matching output image.
     * @throws std::runtime_error On resource or queue failure.
     */
    void Read(Picasso::Image& image) override;

private:

    /**
     * @brief Retain native handles until all dependent resources have been destroyed.
     */
    MetalContext context_;

    /**
     * @brief Compiled stages retained through destruction of the queue-local layer encoder.
     */
    std::shared_ptr<const MetalPipelines> states_;

    /**
     * @brief Tracked effect resources shared by successive draws on this queue.
     */
    std::shared_ptr<MetalLayer> layer_;

    /**
     * @brief Create the single-sample texture used for rendering and sampling on restore.
     * @param width Physical width.
     * @param height Physical height.
     * @throws std::runtime_error If attachment allocation fails.
     */
    void AllocateTarget(int width, int height);

    /**
     * @brief Render a small mesh once at its original subpixel phase.
     * @param command Pending command buffer receiving a mask pass on a cache miss.
     * @param buffer Recycled mesh and placement upload, borrowed through submission.
     * @param mesh Complete uncolored geometry in target clip coordinates.
     * @param placements Translations to check for pixel alignment.
     * @return Whether this batch may reuse a single coverage texture.
     * @throws std::runtime_error If the mask encoder fails.
     */
    bool PrepareMask(
        id<MTLCommandBuffer>       command,
        id<MTLBuffer>              buffer,
        std::span<const Instance>  mesh,
        std::span<const Placement> placements);

    /**
     * @brief Most recent coverage texture retained for pixel-aligned placement.
     */
    id<MTLTexture> mask_ = nil;

    /**
     * @brief Owned copy of the geometry used to validate a mask hit.
     */
    std::vector<Instance> key_;

    /**
     * @brief Clip bounds and texel extent of the cached coverage mask.
     */
    std::array<float, 6> bounds_{};

    /**
     * @brief Single-sample BGRA target.
     */
    id<MTLTexture> target_ = nil;

    /**
     * @brief Lazily allocated readback storage reused after synchronous blit completion.
     */
    id<MTLBuffer> staging_ = nil;

    /**
     * @brief Three upload slots retained until their submitted commands complete.
     */
    std::array<Upload, 3> uploads_{};

    /**
     * @brief Index of the next upload slot to acquire.
     */
    std::size_t next_ = 0;
};

/**
 * @brief Create an isolated target without recompiling the parent's shaders.
 * @param width Physical width.
 * @param height Physical height.
 * @param parent Borrowed parent sharing its queue and pipeline states.
 * @throws std::runtime_error On allocation failure.
 */
MetalDevice::MetalDevice(int width, int height, const MetalDevice& parent)
    : context_(parent.context_), states_(parent.states_), layer_(parent.layer_) {
    center_bias_ = parent.center_bias_;
    AllocateTarget(width, height);
}

/**
 * @brief Allocate a private attachment readable by a later layer shader.
 * @param width Target width.
 * @param height Target height.
 * @throws std::runtime_error On resource failure.
 */
void MetalDevice::AllocateTarget(int width, int height) {
    /*
     * Private attachments stay on the GPU until explicit readback.
     */
    auto texture = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                      width:width
                                                                     height:height
                                                                  mipmapped:NO];
    texture.storageMode = MTLStorageModePrivate;
    texture.usage       = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    target_             = [context_.gpu_ newTextureWithDescriptor:texture];
    if (!target_) {
        throw std::runtime_error("Metal color allocation failed");
    }
}

/**
 * @brief Build a complete BGRA pipeline set without allocating canvas-specific storage.
 * @param gpu Device owning the shader library and all compiled states.
 * @return Compiled stages ready for publication in the device cache.
 * @throws std::runtime_error When the device cannot compile a required stage.
 */
[[nodiscard]] std::shared_ptr<MetalPipelines> CompilePipelines(id<MTLDevice> gpu) {
    auto states = std::make_shared<MetalPipelines>();
    /*
     * Create one strip pipeline for both solid and interpolated coverage.
     */
    NSError* error = nil;
    auto     text  = [NSString
        stringWithFormat:@"%s%s%s%s", kMetalSolid, kMetalGradient, kMetalPaint, kMetalEffects];
    /*
     * Select native SIMD scans only on Apple GPUs with the required operations.
     * Retain the portable shared-memory scan if the optional compiler path fails.
     */
    id<MTLLibrary> library = nil;
    if (@available(macOS 11.0, iOS 14.0, tvOS 14.0, *)) {
        if ([gpu supportsFamily:MTLGPUFamilyApple7]) {
            auto options = [MTLCompileOptions new];
            /*
             * The low terms in compensated gradient arithmetic rely on the
             * written operation order. Contract products only at explicit fma calls.
             */
#if __MAC_OS_X_VERSION_MIN_REQUIRED >= 150000 || __IPHONE_OS_VERSION_MIN_REQUIRED >= 180000 || \
    __TV_OS_VERSION_MIN_REQUIRED >= 180000 || __VISION_OS_VERSION_MIN_REQUIRED >= 20000
            options.mathMode = MTLMathModeSafe;
#else
#if __MAC_OS_X_VERSION_MAX_ALLOWED >= 150000 || __IPHONE_OS_VERSION_MAX_ALLOWED >= 180000 || \
    __TV_OS_VERSION_MAX_ALLOWED >= 180000 || __VISION_OS_VERSION_MAX_ALLOWED >= 20000
            if (@available(macOS 15.0, iOS 18.0, tvOS 18.0, visionOS 2.0, *)) {
                options.mathMode = MTLMathModeSafe;
            } else
#endif
            {
                options.fastMathEnabled = NO;
            }
#endif
            options.preprocessorMacros =
                @{@"XOS_PICASSO_SIMD_SCAN" : @1,
                  @"XOS_PICASSO_FETCH" : @1};
            library = [gpu newLibraryWithSource:text options:options error:&error];
        }
    }
    const bool fetch = library != nil;
    if (!library) {
        library = [gpu newLibraryWithSource:text options:nil error:&error];
    }
    if (!library) {
        throw std::runtime_error(
            error.localizedDescription.UTF8String ?: "Metal shader compilation failed");
    }

    /*
     * Premultiplied sources contribute once to both RGB and alpha.
     */
    auto descriptor              = [MTLRenderPipelineDescriptor new];
    descriptor.rasterSampleCount = 1;
    descriptor.label             = @"Picasso Xpu solid";
    descriptor.vertexFunction    = [library newFunctionWithName:@"Expand"];
    descriptor.fragmentFunction  = [library newFunctionWithName:(fetch ? @"ShadeOver" : @"Shade")];
    auto color                   = descriptor.colorAttachments[0];
    color.pixelFormat            = MTLPixelFormatBGRA8Unorm;
    color.blendingEnabled        = !fetch;
    color.sourceRGBBlendFactor   = MTLBlendFactorOne;
    color.sourceAlphaBlendFactor = MTLBlendFactorOne;
    color.destinationRGBBlendFactor   = MTLBlendFactorOneMinusSourceAlpha;
    color.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    states->solid_ = [gpu newRenderPipelineStateWithDescriptor:descriptor error:&error];
    if (!states->solid_) {
        throw std::runtime_error(
            error.localizedDescription.UTF8String ?: "Metal pipeline creation failed");
    }
    states->InitializeEffects(library, MTLPixelFormatBGRA8Unorm, fetch);
    color.blendingEnabled       = NO;
    descriptor.fragmentFunction = [library newFunctionWithName:@"Shade"];
    states->replace_ = [gpu newRenderPipelineStateWithDescriptor:descriptor error:&error];
    if (!states->replace_) {
        throw std::runtime_error(
            error.localizedDescription.UTF8String ?: "Metal replacement pipeline failed");
    }
    descriptor.fragmentFunction = [library newFunctionWithName:@"SampleSource"];
    states->upload_       = [gpu newRenderPipelineStateWithDescriptor:descriptor error:&error];
    color.blendingEnabled = !fetch;
    if (fetch) {
        descriptor.fragmentFunction = [library newFunctionWithName:@"PaintOver"];
        states->paint_ = [gpu newRenderPipelineStateWithDescriptor:descriptor error:&error];
        if (!states->paint_) {
            throw std::runtime_error(
                error.localizedDescription.UTF8String ?: "Metal paint pipeline failed");
        }
        descriptor.fragmentFunction = [library newFunctionWithName:@"SampleOver"];
    }
    states->sampled_ = [gpu newRenderPipelineStateWithDescriptor:descriptor error:&error];
    if (!states->sampled_ || !states->upload_) {
        throw std::runtime_error(
            error.localizedDescription.UTF8String ?: "Metal sample pipeline failed");
    }
    descriptor.vertexFunction   = [library newFunctionWithName:@"Place"];
    descriptor.fragmentFunction = [library newFunctionWithName:(fetch ? @"CoverOver" : @"Cover")];
    states->cover_ = [gpu newRenderPipelineStateWithDescriptor:descriptor error:&error];
    if (!states->cover_) {
        throw std::runtime_error(
            error.localizedDescription.UTF8String ?: "Metal coverage pipeline failed");
    }
    return states;
}

/**
 * @brief Prepare attachments and source-over blending.
 * @param width Physical width.
 * @param height Physical height.
 * @param host Optional external device and queue.
 * @throws std::runtime_error On Metal initialization failure.
 */
MetalDevice::MetalDevice(int width, int height, const HostContext& host) : context_(host) {
    AllocateTarget(width, height);
    states_ = PipelineStore::Acquire<MetalPipelines>(
        host, Backend::METAL, (__bridge void*)context_.gpu_, [&] {
            return CompilePipelines(context_.gpu_);
        });
    layer_ = std::make_shared<MetalLayer>(*states_);
}

/**
 * @brief Reuse the rasterized feather only across integer translations of a complete mesh.
 * @param command Active upload and render command buffer.
 * @param buffer Upload slot whose previous reader has completed.
 * @param mesh Source triangle strips.
 * @param placements Ordered translations in target clip space.
 * @return False to use the direct triangle pipeline.
 * @throws std::runtime_error On encoder failure.
 */
bool MetalDevice::PrepareMask(
    id<MTLCommandBuffer>       command,
    id<MTLBuffer>              buffer,
    std::span<const Instance>  mesh,
    std::span<const Placement> placements) {
    /*
     * Amortize a single-sample coverage pass across many placements. A mesh
     * with analytic ramps can exceed the inline limit even for a small glyph.
     * Bound the key to the same maximum as the retained geometry cache.
     */
    if (placements.size() < 16 || mesh.size() < 6 || mesh.size() > 1024) {
        return false;
    }
    const double sx = target_.width * 0.5, sy = -double(target_.height) * 0.5;
    for (const auto& p : placements) {
        const auto dx = p.x_ * sx, dy = p.y_ * sy;
        if (std::abs(dx - std::round(dx)) > 0.0001 || std::abs(dy - std::round(dy)) > 0.0001) {
            return false;
        }
    }
    if (mask_ && key_.size() == mesh.size() &&
        std::memcmp(key_.data(), mesh.data(), mesh.size_bytes()) == 0) {
        return true;
    }

    /*
     * Outward rounding includes every sample even if the original path was offscreen.
     */
    double left = INFINITY, top = INFINITY, right = -INFINITY, bottom = -INFINITY;
    for (const auto& band : mesh) {
        for (int i = 0; i < 4; ++i) {
            const double x = (double(band.x_[i]) + 1) * sx, y = (double(band.y_[i]) - 1) * sy;
            left   = std::min(left, std::floor(x));
            right  = std::max(right, std::ceil(x));
            top    = std::min(top, std::floor(y));
            bottom = std::max(bottom, std::ceil(y));
        }
    }
    const auto width = right - left, height = bottom - top;
    if (width < 1 || height < 1 || width > 128 || height > 128) {
        return false;
    }

    /*
     * Use the same single-sample pipeline for coverage and retain only the alpha channel.
     * New textures keep earlier submissions immutable while the GPU is still reading them.
     */
    auto texture = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:target_.pixelFormat
                                                                      width:NSUInteger(width)
                                                                     height:NSUInteger(height)
                                                                  mipmapped:NO];
    texture.storageMode = MTLStorageModePrivate;
    texture.usage       = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    auto mask           = [context_.gpu_ newTextureWithDescriptor:texture];
    if (!mask) {
        return false;
    }
    /*
     * Remap directly into the reserved mesh prefix. The later placement
     * upload starts after this range, so both passes can read the same slot
     * without allocating a temporary vector or overwriting pending vertices.
     */
    key_.reserve(mesh.size());
    auto* local = static_cast<Instance*>(buffer.contents);
    std::memcpy(local, mesh.data(), mesh.size_bytes());
    for (auto& band : std::span(local, mesh.size())) {
        band.color_ = 0xffffffff;
        for (int i = 0; i < 4; ++i) {
            band.x_[i] = float(((double(band.x_[i]) + 1) * sx - left) * 2 / width - 1);
            band.y_[i] = float(1 - ((double(band.y_[i]) - 1) * sy - top) * 2 / height);
        }
    }
    const auto pass        = [MTLRenderPassDescriptor renderPassDescriptor];
    auto       attachment  = pass.colorAttachments[0];
    attachment.texture     = mask;
    attachment.loadAction  = MTLLoadActionClear;
    attachment.storeAction = MTLStoreActionStore;
    attachment.clearColor  = MTLClearColorMake(0, 0, 0, 0);
    auto encoder           = [command renderCommandEncoderWithDescriptor:pass];
    if (!encoder) {
        throw std::runtime_error("Metal mask encoder unavailable");
    }
    const unsigned count = 0;
    [encoder setRenderPipelineState:states_->solid_];
    [encoder setVertexBuffer:buffer offset:0 atIndex:0];
    [encoder setVertexBytes:&count length:sizeof(count) atIndex:1];
    [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip
                vertexStart:0
                vertexCount:4
              instanceCount:mesh.size()];
    [encoder endEncoding];

    /*
     * Both passes use the same queue, so the normal resource dependency orders mask reads.
     */
    key_.assign(mesh.begin(), mesh.end());
    mask_   = mask;
    bounds_ = {
        float(left / sx - 1),
        float(top / sy + 1),
        float(width / sx),
        float(height / sy),
        float(width),
        float(height)};
    return true;
}

/**
 * @brief Recycle an upload only after its previous GPU reader completes.
 * @param bands Ordered instances borrowed until return.
 * @param clear Replacement ARGB or load on absence.
 * @param replace Write source pixels directly instead of blending over the target.
 * @throws std::runtime_error On command or buffer failure.
 */
void MetalDevice::Submit(
    std::span<const Instance>    bands,
    std::optional<std::uint32_t> clear,
    bool                         replace) {
    SubmitMesh(bands, {}, clear, replace, nullptr);
}

/**
 * @brief Pack one immutable strip stream followed by any per-instance translations.
 * @param mesh Ordered shared geometry.
 * @param placements Per-draw clip deltas and colors, empty for direct submission.
 * @param clear Initial clear color or load on absence.
 * @param replace Write source pixels directly instead of blending over the target.
 * @param source Optional pixel source for the current draw.
 * @return True once committed.
 * @throws std::runtime_error For allocation or command failures.
 */
bool MetalDevice::SubmitMesh(
    std::span<const Instance>    mesh,
    std::span<const Placement>   placements,
    std::optional<std::uint32_t> clear,
    bool                         replace,
    const PixelSource*           source) {
    const auto bytes = mesh.size_bytes() + placements.size_bytes();
    @autoreleasepool {
        /*
         * A short batch fits in Metal's inline constant storage.
         */
        auto& slot = uploads_[next_];
        Finish(slot.command_);
        if (source && !source->attachment_) {
            UploadSource(context_.gpu_, slot.pixels_, source->paint_, &source->image_);
            if (source->paint_ && source->paint_->brush_) {
                const auto* brush = source->paint_->brush_;
                UploadSource(context_.gpu_, slot.brush_, brush, brush->bitmap_);
            }
        }
        constexpr std::size_t kInlineLimit = 4096;
        if (bytes > kInlineLimit || !placements.empty()) {
            if (slot.buffer_.length < bytes) {
                slot.buffer_ = [context_.gpu_ newBufferWithLength:std::bit_ceil(bytes)
                                                          options:MTLResourceStorageModeShared];
                if (!slot.buffer_) {
                    throw std::runtime_error("Metal instance allocation failed");
                }
            }
        }

        /*
         * Store the color attachment for subsequent incremental passes.
         */
        auto pass         = [MTLRenderPassDescriptor renderPassDescriptor];
        auto color        = pass.colorAttachments[0];
        color.texture     = target_;
        color.loadAction  = clear ? MTLLoadActionClear : MTLLoadActionLoad;
        color.storeAction = MTLStoreActionStore;
        if (clear) {
            color.clearColor = MTLClearColorMake(
                ((*clear >> 16) & 255) / 255.,
                ((*clear >> 8) & 255) / 255.,
                (*clear & 255) / 255.,
                (*clear >> 24) / 255.);
        }

        /*
         * One ordered draw covers every strip. A clear-only pass needs no vertex buffer.
         */
        auto       command = [context_.queue_ commandBuffer];
        const bool tiled =
            !replace && !source && PrepareMask(command, slot.buffer_, mesh, placements);
        /*
         * The coverage pipeline reads only placements. Its geometry was expanded
         * into the mask at creation time and never needs a second upload.
         */
        if (bytes > kInlineLimit || !placements.empty()) {
            auto* destination = static_cast<std::byte*>(slot.buffer_.contents);
            if (!tiled) {
                std::memcpy(destination, mesh.data(), mesh.size_bytes());
            }
            if (!placements.empty()) {
                std::memcpy(
                    destination + mesh.size_bytes(), placements.data(), placements.size_bytes());
            }
        }
        /*
         * Compute and blit encoders must finish before the attachment is loaded.
         */
        id<MTLTexture> direct     = nil;
        auto           foreground = slot.pixels_;
        if (source && source->paint_ && !source->paint_->steps_.empty()) {
            foreground = layer_->ProcessImage(command, *source, foreground);
        }
        const bool inlineLayer =
            source && source->layer_ && layer_->CanInline(*source, mesh, target_);
        if (source && source->layer_ && !inlineLayer) {
            /*
             * The child stores into a private texture. Tracked resources and
             * the shared queue order this read after its last render pass.
             */
            id<MTLTexture> child = nil;
            if (source->attachment_) {
                child = static_cast<const MetalDevice&>(*source->attachment_).target_;
                if (!source->layer_->content_ && !source->layer_->backdrop_) {
                    direct = child;
                }
            }
            foreground = layer_->Prepare(command, target_, *source, direct, foreground, child);
        }
        auto encoder = [command renderCommandEncoderWithDescriptor:pass];
        if (!encoder) {
            mask_ = nil;
            throw std::runtime_error("Metal render encoder unavailable");
        }
        if (inlineLayer) {
            layer_->DrawInline(encoder, *source);
        } else if (tiled) {
            [encoder setRenderPipelineState:states_->cover_];
            [encoder setVertexBuffer:slot.buffer_ offset:mesh.size_bytes() atIndex:0];
            [encoder setVertexBytes:bounds_.data() length:sizeof(bounds_) atIndex:1];
            [encoder setFragmentTexture:mask_ atIndex:0];
            [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip
                        vertexStart:0
                        vertexCount:4
                      instanceCount:placements.size()];
        } else if (!mesh.empty()) {
            if (source) {
                const int layout[] = {
                    source->x_, source->y_, source->image_.Width(), source->image_.Height()};
                if (direct) {
                    [encoder setFragmentTexture:direct atIndex:0];
                } else {
                    [encoder setFragmentBuffer:foreground offset:0 atIndex:0];
                }
                [encoder setFragmentBytes:layout length:sizeof(layout) atIndex:1];
                if (source->paint_) {
                    /*
                     * The trailing host span has no device representation. The twelve
                     * preceding vectors contain only copied scalar uniforms.
                     */
                    constexpr auto kParameters = offsetof(PaintSource, stops_);
                    static_assert(kParameters == 192);
                    [encoder setRenderPipelineState:states_->paint_];
                    [encoder setFragmentBytes:source->paint_ length:kParameters atIndex:2];
                    const auto* brush = source->paint_->brush_;
                    [encoder setFragmentBuffer:(brush ? slot.brush_ : foreground)
                                        offset:0
                                       atIndex:3];
                    [encoder setFragmentBytes:(brush ? brush : source->paint_)
                                       length:kParameters
                                      atIndex:4];
                } else if (source->layer_) {
                    if (source->layer_->shadow_color_) {
                        /*
                         * The unshifted source stays live alongside the blurred
                         * mask. Bind its original placement before normalization.
                         */
                        [encoder setFragmentBuffer:slot.pixels_ offset:0 atIndex:3];
                        [encoder setFragmentBytes:layout length:sizeof(layout) atIndex:4];
                    }
                    layer_->Bind(encoder, *source->layer_, direct != nil);
                } else {
                    const unsigned mode[] = {
                        source->mask_, source->clip_after_blend_, source->mask_opacity_};
                    [encoder
                        setRenderPipelineState:(replace ? states_->upload_ : states_->sampled_)];
                    [encoder setFragmentBytes:mode length:sizeof(mode) atIndex:2];
                }
            } else {
                [encoder setRenderPipelineState:(replace ? states_->replace_ : states_->solid_)];
            }
            if (bytes <= kInlineLimit && placements.empty()) {
                [encoder setVertexBytes:mesh.data() length:bytes atIndex:0];
            } else {
                [encoder setVertexBuffer:slot.buffer_ offset:0 atIndex:0];
            }
            const auto count = placements.empty() ? 0u : static_cast<unsigned>(mesh.size());
            [encoder setVertexBytes:&count length:sizeof(count) atIndex:1];
            [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip
                        vertexStart:0
                        vertexCount:4
                      instanceCount:mesh.size() * std::max<std::size_t>(1, placements.size())];
        }
        [encoder endEncoding];
        [command commit];
        slot.command_ = command;
        next_         = (next_ + 1) % uploads_.size();
        return true;
    }
}

/**
 * @brief Drain outstanding slots without discarding their capacity.
 * @throws std::runtime_error On GPU failure.
 */
void MetalDevice::Wait() {
    for (auto& slot : uploads_) {
        Finish(slot.command_);
        slot.command_ = nil;
    }
}

/**
 * @brief Copy little-endian BGRA into native ARGB words.
 * @param image Borrowed destination.
 * @throws std::runtime_error On failed copy.
 */
void MetalDevice::Read(Picasso::Image& image) {
    @autoreleasepool {
        /*
         * Align staging rows independently of Picasso's row stride.
         */
        const auto bytes = target_.width * 4;
        const auto pitch = (bytes + 255) & ~NSUInteger(255);
        if (!staging_) {
            staging_ = [context_.gpu_ newBufferWithLength:pitch * target_.height
                                                  options:MTLResourceStorageModeShared];
        }
        auto command = [context_.queue_ commandBuffer];
        auto blit    = [command blitCommandEncoder];
        if (!staging_ || !blit) {
            throw std::runtime_error("Metal readback allocation failed");
        }
        [blit copyFromTexture:target_
                         sourceSlice:0
                         sourceLevel:0
                        sourceOrigin:MTLOriginMake(0, 0, 0)
                          sourceSize:MTLSizeMake(target_.width, target_.height, 1)
                            toBuffer:staging_
                   destinationOffset:0
              destinationBytesPerRow:pitch
            destinationBytesPerImage:pitch * target_.height];
        [blit endEncoding];
        [command commit];
        Finish(command);
        Wait();

        /*
         * The queue has finished writing the shared buffer.
         */
        const auto* source      = static_cast<const std::byte*>(staging_.contents);
        auto*       destination = reinterpret_cast<std::byte*>(image.Pixels().data());
        const auto  stride      = image.RowBytes();
        if (stride == bytes && pitch == bytes) {
            std::memcpy(destination, source, bytes * target_.height);
            return;
        }
        for (int y = 0; y < image.Height(); ++y) {
            std::memcpy(destination + y * stride, source + y * pitch, bytes);
        }
    }
}

}

/**
 * @brief Bound autoreleased initialization objects to device creation.
 * @param width Pixel width.
 * @param height Pixel height.
 * @param host Optional external device and queue.
 * @return Owned Metal device.
 * @throws std::runtime_error On unavailable hardware.
 */
std::unique_ptr<Device> MakeMetalDevice(int width, int height, const HostContext& host) {
    @autoreleasepool {
        return std::make_unique<MetalDevice>(width, height, host);
    }
}

}
