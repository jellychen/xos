/**
 * @file volume-projection.h
 * @brief Single-entry Metal cache for a stationary opaque field's visible surface.
 */

#ifndef NXR_RENDER_METAL_VOLUME_PROJECTION_H
#define NXR_RENDER_METAL_VOLUME_PROJECTION_H

#include "volume-cache.h"
#include "../../scene-raster-uniforms.h"
#include "../../raster-material.h"
#include "../../../core/pixel-size.h"

#include <cstring>

namespace XOS::Nerion::Detail {

/**
 * @brief Retain one color/depth pair per device, independent of other objects in the scene.
 */
class MetalVolumeProjection final {
public:

    /**
     * @brief Release the cache after the packet expires. Never wait on an incomplete writer.
     */
    void Collect() {
        if (owner_.expired()) {
            color_  = nil;
            depth_  = nil;
            writer_ = nil;
            valid_  = false;
        } else if (writer_ && writer_.status == MTLCommandBufferStatusCompleted) {
            valid_  = true;
            writer_ = nil;
        } else if (writer_ && writer_.status == MTLCommandBufferStatusError) {
            writer_ = nil;
        }
    }

    /**
     * @brief A range-local hint avoids scanning unrelated meshes for a previous volume draw.
     */
    [[nodiscard]] std::size_t Candidate() const noexcept {
        return index_;
    }

    /**
     * @brief Remember the first uncached view without allocating anything for a moving camera.
     */
    void Observe(
        std::size_t                              index,
        const std::shared_ptr<const VolumeDraw>& owner,
        const Matrix&                            clip,
        PixelSize                                size,
        bool                                     hdr,
        const SceneRasterUniforms&               raster) {
        if (!Matches(owner, clip, size, hdr, raster)) {
            owner_  = owner;
            clip_   = clip;
            size_   = size;
            hdr_    = hdr;
            raster_ = raster;
            valid_  = false;
            writer_ = nil;
        }
        index_ = index;
    }

    /**
     * @brief Only a repeated view creates the isolated layer. Reuse it through the ordinary
     * depth test, so unrelated objects can still move in front of or behind the field.
     */
    template <class CreateTexture, class GetPipeline>
    bool Prepare(
        id<MTLCommandBuffer>                     commands,
        MetalVolumeCache&                        volumes,
        const std::shared_ptr<const VolumeDraw>& owner,
        const Matrix&                            clip,
        PixelSize                                size,
        bool                                     hdr,
        const SceneRasterUniforms&               raster,
        id<MTLDepthStencilState>                 depthState,
        const CreateTexture&                     create,
        const GetPipeline&                       pipeline) {
        if (!Matches(owner, clip, size, hdr, raster) || owner->transforms_.empty()) {
            return false;
        }
        if (valid_) {
            return true;
        }
        /*
         * Busy and abandoned encoders cannot supply a proven result. Bound
         * the optional color and depth storage to 32 MiB at either format.
         */
        if (writer_ ||
            std::int64_t(size.width_) * size.height_ * (hdr ? 12 : 8) > 32 * 1024 * 1024) {
            return false;
        }
        const auto format = hdr ? MTLPixelFormatRGBA16Float : MTLPixelFormatBGRA8Unorm;
        if (!color_ || color_.width != unsigned(size.width_) ||
            color_.height != unsigned(size.height_) || color_.pixelFormat != format || !depth_) {
            color_ = nil;
            depth_ = nil;
            color_ = create(format);
            depth_ = create(MTLPixelFormatDepth32Float);
        }
        if (!color_ || !depth_) {
            return false;
        }

        auto* descriptor                       = [MTLRenderPassDescriptor renderPassDescriptor];
        auto* color                            = descriptor.colorAttachments[0];
        color.texture                          = color_;
        color.loadAction                       = MTLLoadActionClear;
        color.clearColor                       = MTLClearColorMake(0, 0, 0, 0);
        color.storeAction                      = MTLStoreActionStore;
        descriptor.depthAttachment.texture     = depth_;
        descriptor.depthAttachment.loadAction  = MTLLoadActionClear;
        descriptor.depthAttachment.clearDepth  = 1;
        descriptor.depthAttachment.storeAction = MTLStoreActionStore;
        const auto state                       = pipeline();
        auto       encoder = [commands renderCommandEncoderWithDescriptor:descriptor];
        if (!encoder) {
            return false;
        }
        try {
            [encoder setRenderPipelineState:state];
            [encoder setDepthStencilState:depthState];
            [encoder setFragmentBytes:&raster length:sizeof(raster) atIndex:4];
            constexpr RasterMaterial material{};
            [encoder setFragmentBytes:&material length:sizeof(material) atIndex:5];
            volumes.Encode(encoder, owner, clip, size.width_, size.height_);
        } catch (...) {
            [encoder endEncoding];
            throw;
        }
        [encoder endEncoding];
        writer_ = commands;
        return true;
    }

    /**
     * @brief The cached sample's depth, including a hit on the far plane, is independent of alpha.
     */
    void Draw(id<MTLRenderCommandEncoder> encoder) const {
        [encoder setFragmentTexture:color_ atIndex:0];
        [encoder setFragmentTexture:depth_ atIndex:1];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    }

private:

    /**
     * @brief Exact comparisons prevent stale fog, clipping, projection and transfer data.
     */
    [[nodiscard]] bool Matches(
        const std::shared_ptr<const VolumeDraw>& owner,
        const Matrix&                            clip,
        PixelSize                                size,
        bool                                     hdr,
        const SceneRasterUniforms&               raster) const {
        return owner && owner_.lock() == owner && clip_ == clip && size_ == size && hdr_ == hdr &&
               std::memcmp(&raster_, &raster, sizeof(raster)) == 0;
    }

    /**
     * @brief Last observed draw and camera, including viewport and temporal jitter.
     */
    std::weak_ptr<const VolumeDraw> owner_;
    Matrix                          clip_{1};
    PixelSize                       size_{};
    SceneRasterUniforms             raster_{};
    std::size_t                     index_{std::size_t(-1)};
    bool                            hdr_{};

    /**
     * @brief Successful completion is required for reuse across command buffers.
     */
    bool                 valid_{};
    id<MTLCommandBuffer> writer_{};
    id<MTLTexture>       color_{};
    id<MTLTexture>       depth_{};
};

}  // namespace XOS::Nerion::Detail

#endif
