/**
 * @file metal-device.mm
 * @brief Persistent Metal render targets and triple-buffered strip submissions.
 */

#include "metal-device.h"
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
     * @brief Fence protecting writes by the CPU.
     */
    id<MTLCommandBuffer> command_ = nil;
};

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
     * @brief Commit one asynchronous pass.
     * @param bands Borrowed strips.
     * @param clear Initial color or load on absence.
     * @throws std::runtime_error On encoding failure.
     */
    void Submit(std::span<const Instance> bands, std::optional<std::uint32_t> clear) override;

    /**
     * @brief Bind geometry once for a batch of translated paths.
     * @param mesh Shared strip stream.
     * @param placements Clip translations and colors, empty for direct strips.
     * @param clear Replacement ARGB or load on absence.
     * @return True after committing the pass.
     * @throws std::runtime_error On encoding failure.
     */
    bool SubmitMesh(
        std::span<const Instance>    mesh,
        std::span<const Placement>   placements,
        std::optional<std::uint32_t> clear) override;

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
     * @brief Pipeline for drawing coverage geometry into the color target.
     */
    id<MTLRenderPipelineState> pipeline_ = nil;

    /**
     * @brief Render a small mesh once at its original subpixel phase.
     * @param command Pending command buffer receiving a mask pass on a cache miss.
     * @param mesh Complete uncolored geometry in target clip coordinates.
     * @param placements Translations to check for pixel alignment.
     * @return Whether this batch may reuse a single coverage texture.
     * @throws std::runtime_error If the mask encoder fails.
     */
    bool PrepareMask(
        id<MTLCommandBuffer>       command,
        std::span<const Instance>  mesh,
        std::span<const Placement> placements);

    /**
     * @brief Pipeline for compositing the reusable coverage mask.
     */
    id<MTLRenderPipelineState> cover_ = nil;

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
     * @brief Three upload slots retained until their submitted commands complete.
     */
    std::array<Upload, 3> uploads_{};

    /**
     * @brief Index of the next upload slot to acquire.
     */
    std::size_t next_ = 0;
};

/**
 * @brief Prepare attachments and source-over blending.
 * @param width Physical width.
 * @param height Physical height.
 * @param host Optional external device and queue.
 * @throws std::runtime_error On Metal initialization failure.
 */
MetalDevice::MetalDevice(int width, int height, const HostContext& host) : context_(host) {
    /*
     * Private attachments stay on the GPU until explicit readback.
     */
    auto texture = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                      width:width
                                                                     height:height
                                                                  mipmapped:NO];
    texture.storageMode = MTLStorageModePrivate;
    texture.usage       = MTLTextureUsageRenderTarget;
    target_             = [context_.gpu_ newTextureWithDescriptor:texture];
    if (!target_) {
        throw std::runtime_error("Metal color allocation failed");
    }

    /*
     * Create one strip pipeline for both solid and interpolated coverage.
     */
    NSError* error = nil;
    auto library   = [context_.gpu_ newLibraryWithSource:[NSString stringWithUTF8String:kMetalSolid]
                                               options:nil
                                                 error:&error];
    if (!library) {
        throw std::runtime_error(
            error.localizedDescription.UTF8String ?: "Metal shader compilation failed");
    }

    /*
     * Premultiplied sources contribute once to both RGB and alpha.
     */
    auto descriptor                   = [MTLRenderPipelineDescriptor new];
    descriptor.label                  = @"Picasso Xpu solid";
    descriptor.vertexFunction         = [library newFunctionWithName:@"Expand"];
    descriptor.fragmentFunction       = [library newFunctionWithName:@"Shade"];
    auto color                        = descriptor.colorAttachments[0];
    color.pixelFormat                 = target_.pixelFormat;
    color.blendingEnabled             = YES;
    color.sourceRGBBlendFactor        = MTLBlendFactorOne;
    color.sourceAlphaBlendFactor      = MTLBlendFactorOne;
    color.destinationRGBBlendFactor   = MTLBlendFactorOneMinusSourceAlpha;
    color.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    pipeline_ = [context_.gpu_ newRenderPipelineStateWithDescriptor:descriptor error:&error];
    if (!pipeline_) {
        throw std::runtime_error(
            error.localizedDescription.UTF8String ?: "Metal pipeline creation failed");
    }
    descriptor.vertexFunction   = [library newFunctionWithName:@"Place"];
    descriptor.fragmentFunction = [library newFunctionWithName:@"Cover"];
    cover_ = [context_.gpu_ newRenderPipelineStateWithDescriptor:descriptor error:&error];
    if (!cover_) {
        throw std::runtime_error(
            error.localizedDescription.UTF8String ?: "Metal coverage pipeline failed");
    }
}

/**
 * @brief Reuse the rasterized feather only across integer translations of a complete mesh.
 * @param command Active upload and render command buffer.
 * @param mesh Source triangle strips.
 * @param placements Ordered translations in target clip space.
 * @return False to use the direct triangle pipeline.
 * @throws std::runtime_error On encoder failure.
 */
bool MetalDevice::PrepareMask(
    id<MTLCommandBuffer>       command,
    std::span<const Instance>  mesh,
    std::span<const Placement> placements) {
    /*
     * Restrict reuse to small meshes where an inline upload and a single tile suffice.
     */
    if (placements.size() < 16 || mesh.size() < 6 || mesh.size_bytes() > 4096) {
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
    std::vector<Instance> local(mesh.begin(), mesh.end());
    for (auto& band : local) {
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
    [encoder setRenderPipelineState:pipeline_];
    [encoder setVertexBytes:local.data() length:mesh.size_bytes() atIndex:0];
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
 * @throws std::runtime_error On command or buffer failure.
 */
void MetalDevice::Submit(std::span<const Instance> bands, std::optional<std::uint32_t> clear) {
    SubmitMesh(bands, {}, clear);
}

/**
 * @brief Pack one immutable strip stream followed by any per-instance translations.
 * @param mesh Ordered shared geometry.
 * @param placements Per-draw clip deltas and colors, empty for direct submission.
 * @param clear Initial clear color or load on absence.
 * @return True once committed.
 * @throws std::runtime_error For allocation or command failures.
 */
bool MetalDevice::SubmitMesh(
    std::span<const Instance>    mesh,
    std::span<const Placement>   placements,
    std::optional<std::uint32_t> clear) {
    const auto bytes = mesh.size_bytes() + placements.size_bytes();
    @autoreleasepool {
        /*
         * A short batch fits in Metal's inline constant storage.
         */
        auto& slot = uploads_[next_];
        Finish(slot.command_);
        constexpr std::size_t kInlineLimit = 4096;
        if (bytes > kInlineLimit || !placements.empty()) {
            if (slot.buffer_.length < bytes) {
                slot.buffer_ = [context_.gpu_ newBufferWithLength:std::bit_ceil(bytes)
                                                          options:MTLResourceStorageModeShared];
                if (!slot.buffer_) {
                    throw std::runtime_error("Metal instance allocation failed");
                }
            }
            std::memcpy(slot.buffer_.contents, mesh.data(), mesh.size_bytes());
            if (!placements.empty()) {
                std::memcpy(
                    static_cast<std::byte*>(slot.buffer_.contents) + mesh.size_bytes(),
                    placements.data(),
                    placements.size_bytes());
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
        const bool tiled   = PrepareMask(command, mesh, placements);
        auto       encoder = [command renderCommandEncoderWithDescriptor:pass];
        if (!encoder) {
            mask_ = nil;
            throw std::runtime_error("Metal render encoder unavailable");
        }
        if (tiled) {
            [encoder setRenderPipelineState:cover_];
            [encoder setVertexBuffer:slot.buffer_ offset:mesh.size_bytes() atIndex:0];
            [encoder setVertexBytes:bounds_.data() length:sizeof(bounds_) atIndex:1];
            [encoder setFragmentTexture:mask_ atIndex:0];
            [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip
                        vertexStart:0
                        vertexCount:4
                      instanceCount:placements.size()];
        } else if (!mesh.empty()) {
            [encoder setRenderPipelineState:pipeline_];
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
        const auto bytes   = target_.width * 4;
        const auto pitch   = (bytes + 255) & ~NSUInteger(255);
        auto       staging = [context_.gpu_ newBufferWithLength:pitch * target_.height
                                                  options:MTLResourceStorageModeShared];
        auto       command = [context_.queue_ commandBuffer];
        auto       blit    = [command blitCommandEncoder];
        if (!staging || !blit) {
            throw std::runtime_error("Metal readback allocation failed");
        }
        [blit copyFromTexture:target_
                         sourceSlice:0
                         sourceLevel:0
                        sourceOrigin:MTLOriginMake(0, 0, 0)
                          sourceSize:MTLSizeMake(target_.width, target_.height, 1)
                            toBuffer:staging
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
        for (int y = 0; y < image.Height(); ++y) {
            std::memcpy(
                image.Row(y).data(),
                static_cast<const std::byte*>(staging.contents) + y * pitch,
                bytes);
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
