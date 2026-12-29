/**
 * @file metal-video-importer.mm
 * @brief Samples VideoToolbox surfaces in Ganesh without a pixel transfer.
 */

#include "metal-video-importer.h"

#include "include/gpu/ganesh/GrYUVABackendTextures.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/mtl/GrMtlBackendSurface.h"

namespace XOS::UI::Detail {
namespace {
/**
 * @brief Limit decoder surfaces held by delayed picture playback.
 */
constexpr long kMaxPictures = 16;

/**
 * @brief Keep both Core Video views and their pool slot alive until Skia releases all planes.
 */
struct MetalPlanes {
    /**
     * @brief Outlives both plane views.
     */
    std::shared_ptr<sk_cfp<CVMetalTextureCacheRef>> cache_;

    /**
     * @brief Original decoder surface.
     */
    std::shared_ptr<const AV::VideoSurface> source_;

    /**
     * @brief Luma and chroma bindings.
     */
    sk_cfp<CVMetalTextureRef> textures_[2];
};

}  // namespace

/**
 * @brief Bind exactly the Metal device that created the target, including external GPUs.
 * @param context Context for the current operation.
 * @param device Native device for this operation.
 */
MetalVideoImporter::MetalVideoImporter(GrDirectContext& context, id<MTLDevice> device)
    : VideoImporter(context), device_(device) {
}

/**
 * @brief Import only compatible bi-planar buffers. Other formats use the portable path.
 * @param surface Native or rendering surface.
 * @param info Metadata for the current operation.
 * @return Imported image, or null when this path cannot handle the frame.
 */
sk_sp<SkImage> MetalVideoImporter::Import(
    const std::shared_ptr<const AV::VideoSurface>& surface,
    const SkYUVAInfo&                              info) {
    using Surface = AV::VideoSurface;
    if (surface->storage_ != Surface::Storage::CORE_VIDEO || !surface->native_handle_ ||
        info.numPlanes() != 2 || context_.abandoned()) {
        return {};
    }
    auto buffer = static_cast<CVPixelBufferRef>(surface->native_handle_);
    if (CVPixelBufferGetPlaneCount(buffer) != 2 || !CVPixelBufferGetIOSurface(buffer)) {
        return {};
    }
    const auto format = CVPixelBufferGetPixelFormatType(buffer);
    const bool wide   = surface->format_ == Surface::Format::P010;
    if (wide ? (format != kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange &&
                format != kCVPixelFormatType_420YpCbCr10BiPlanarFullRange)
             : (format != kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange &&
                format != kCVPixelFormatType_420YpCbCr8BiPlanarFullRange)) {
        return {};
    }
    if (!cache_) {
        auto                   owner = std::make_shared<sk_cfp<CVMetalTextureCacheRef>>();
        CVMetalTextureCacheRef cache = nullptr;
        const auto result = CVMetalTextureCacheCreate(nullptr, nullptr, device_, nullptr, &cache);
        owner->reset(cache);
        if (result != kCVReturnSuccess || !cache) {
            return {};
        }
        cache_ = std::move(owner);
    }

    /*
     * Only the device thread creates views. Ganesh may release old pictures on another
     * thread. Each picture holds exactly one cache reference until both planes retire.
     */
    if (cache_.use_count() > kMaxPictures) {
        busy_ = true;
        return {};
    }
    auto owner     = std::make_unique<MetalPlanes>();
    owner->cache_  = cache_;
    owner->source_ = surface;
    SkISize sizes[SkYUVAInfo::kMaxPlanes];
    info.planeDimensions(sizes);
    GrBackendTexture planes[SkYUVAInfo::kMaxPlanes];
    for (int i = 0; i < 2; ++i) {
        const auto width  = CVPixelBufferGetWidthOfPlane(buffer, i);
        const auto height = CVPixelBufferGetHeightOfPlane(buffer, i);
        if (width != static_cast<size_t>(sizes[i].width()) ||
            height != static_cast<size_t>(sizes[i].height())) {
            return {};
        }
        const auto        type   = i == 0 ? (wide ? MTLPixelFormatR16Unorm : MTLPixelFormatR8Unorm)
                                          : (wide ? MTLPixelFormatRG16Unorm : MTLPixelFormatRG8Unorm);
        CVMetalTextureRef view   = nullptr;
        const auto        result = CVMetalTextureCacheCreateTextureFromImage(
            nullptr, cache_->get(), buffer, nullptr, type, width, height, i, &view);
        owner->textures_[i].reset(view);
        if (result != kCVReturnSuccess || !view) {
            if (result == kCVReturnAllocationFailed ||
                result == kCVReturnWouldExceedAllocationThreshold) {
                CVMetalTextureCacheFlush(cache_->get(), 0);
                busy_ = true;
            }
            return {};
        }
        auto texture = CVMetalTextureGetTexture(view);
        if (!texture || texture.device != device_) {
            return {};
        }
        GrMtlTextureInfo native;
        native.fTexture.retain((__bridge const void*)texture);
        planes[i] = GrBackendTextures::MakeMtl(
            sizes[i].width(), sizes[i].height(), skgpu::Mipmapped::kNo, native);
    }
    GrYUVABackendTextures textures(info, planes, kTopLeft_GrSurfaceOrigin);
    if (!textures.isValid()) {
        return {};
    }
    return SkImages::TextureFromYUVATextures(
        &context_,
        textures,
        nullptr,
        [](void* state) { delete static_cast<MetalPlanes*>(state); },
        owner.release());
}

}  // namespace XOS::UI::Detail
