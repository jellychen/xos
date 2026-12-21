/**
 * @file volume-cache.h
 * @brief Retain immutable grid and placement uploads independently on each Metal device.
 */

#ifndef NXR_RENDER_METAL_VOLUME_CACHE_H
#define NXR_RENDER_METAL_VOLUME_CACHE_H

#include "../../volume-draw.h"
#include "../../clip-shift.h"
#include "volume-uniforms.h"

#import <Metal/Metal.h>

#include <glm/matrix.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Upload once per storage identity. Submitted command buffers retain their own resources.
 */
class MetalVolumeCache final {
public:

    /**
     * @brief Drop expired CPU owners before encoding the next frame.
     */
    void Collect() {
        const auto expired = [](const auto& entry) { return entry.first.expired(); };
        std::erase_if(fields_, expired);
        std::erase_if(placements_, expired);
        std::erase_if(ramps_, expired);
    }

    /**
     * @brief Draw opaque placements using the active scene attachments and depth policy.
     */
    void Encode(
        id<MTLRenderCommandEncoder>              encoder,
        const std::shared_ptr<const VolumeDraw>& packet,
        const Matrix&                            transform,
        int                                      width,
        int                                      height) {
        const auto& draw = *packet;
        if (draw.transforms_.empty() || glm::determinant(glm::dmat4(transform)) == 0) {
            return;
        }
        auto  device = encoder.device;
        auto& field  = fields_[draw.samples_];
        if (!field) {
            const auto size        = draw.size_;
            auto*      descriptor  = [MTLTextureDescriptor new];
            descriptor.textureType = MTLTextureType3D;
            descriptor.width       = size.x;
            descriptor.height      = size.y;
            descriptor.depth       = size.z;
            /*
             * A normalized byte grid can be four times smaller on the GPU.
             * Only pack when every sample round-trips exactly. Arbitrary
             * scientific data retains its original 32-bit representation.
             */
            const auto& values     = *draw.samples_;
            const auto  bytes      = draw.PackSamples();
            descriptor.pixelFormat = bytes.empty() ? MTLPixelFormatR32Float : MTLPixelFormatR8Unorm;
            descriptor.usage       = MTLTextureUsageShaderRead;
            field                  = [device newTextureWithDescriptor:descriptor];
            if (!field) {
                throw std::runtime_error("Cannot allocate Metal scalar volume");
            }
            const auto  stride = size.x * (bytes.empty() ? sizeof(float) : 1);
            const void* data =
                bytes.empty() ? static_cast<const void*>(values.data()) : bytes.data();
            [field replaceRegion:MTLRegionMake3D(0, 0, 0, size.x, size.y, size.z)
                     mipmapLevel:0
                           slice:0
                       withBytes:data
                     bytesPerRow:stride
                   bytesPerImage:stride * size.y];
        }

        auto& transforms = placements_[packet];
        if (!transforms) {
            transforms = [device newBufferWithBytes:draw.transforms_.data()
                                             length:draw.transforms_.size() * sizeof(Matrix)
                                            options:MTLResourceStorageModeShared];
            if (!transforms) {
                throw std::runtime_error("Cannot allocate Metal volume instances");
            }
        }

        /*
         * Bind a valid single texel for analytic modes. Grayscale bypasses
         * the ramp entirely and never reads the placeholder.
         */
        const auto extent = draw.colors_.empty() ? 0u : unsigned(draw.colors_[0].size());
        auto&      ramp   = ramps_[packet];
        if (!ramp) {
            auto* descriptor =
                [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float
                                                                   width:std::max(1u, extent)
                                                                  height:1
                                                               mipmapped:draw.colors_.size() > 1];
            descriptor.usage = MTLTextureUsageShaderRead;
            ramp             = [device newTextureWithDescriptor:descriptor];
            if (!ramp) {
                throw std::runtime_error("Cannot allocate Metal volume transfer texture");
            }
            for (std::size_t i = 0; i < draw.colors_.size(); ++i) {
                const auto& colors = draw.colors_[i];
                [ramp replaceRegion:MTLRegionMake2D(0, 0, colors.size(), 1)
                        mipmapLevel:i
                          withBytes:colors.data()
                        bytesPerRow:colors.size() * sizeof(glm::vec4)];
            }
        }

        /*
         * Compute the homogeneous derivative before rounding the inverse.
         * Near-plane subtraction loses precision for small distant boxes.
         */
        const auto inv = glm::inverse(glm::dmat4(transform));
        Matrix     direction{0};
        for (int i : {0, 1, 3}) {
            direction[i] = inv[2] * inv[i].w - inv[i] * inv[2].w;
        }
        const MetalVolumeUniforms camera{
            transform,
            Matrix(inv),
            direction,
            {draw.offset_, draw.range_.x},
            {draw.span_, float(extent)},
            {2.f / width, -2.f / height, draw.range_.y, draw.range_.z},
            draw.settings_
        };
        [encoder setVertexBytes:&camera length:sizeof(camera) atIndex:12];
        [encoder setFragmentBytes:&camera length:sizeof(camera) atIndex:0];
        [encoder setVertexBuffer:transforms offset:0 atIndex:18];
        [encoder setFragmentBuffer:transforms offset:0 atIndex:12];
        [encoder setFragmentTexture:field atIndex:0];
        [encoder setFragmentTexture:ramp atIndex:1];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip
                    vertexStart:0
                    vertexCount:4
                  instanceCount:draw.transforms_.size() / 2];
    }

private:

    /**
     * @brief Changing a cutoff or placement must not upload the scalar array again.
     */
    std::map<std::weak_ptr<const std::vector<float>>, id<MTLTexture>, std::owner_less<void>>
        fields_;

    /**
     * @brief Per-edit transforms and transfer curves shared between all views.
     */
    std::map<std::weak_ptr<const VolumeDraw>, id<MTLBuffer>, std::owner_less<void>>  placements_;
    std::map<std::weak_ptr<const VolumeDraw>, id<MTLTexture>, std::owner_less<void>> ramps_;
};

}  // namespace XOS::Nerion::Detail

#endif
