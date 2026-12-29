/**
 * @file video-presenter.cc
 * @brief Uses shared textures or compact planes when the paint device can sample them.
 */

#if defined(XOS_UI_HAS_VIDEO)
#include "video-presenter.h"
#include "video-importer.h"
#include "../paint-device-transform.h"

#include "include/core/SkData.h"
#include "include/core/SkYUVAPixmaps.h"
#include "include/gpu/ganesh/SkImageGanesh.h"

namespace XOS::UI::Detail {
namespace {
using Surface = AV::VideoSurface;
using Output  = AV::FrameOutput;
using Path    = VideoPlaybackStatus::Presentation;

#if !defined(XOS_UI_APPKIT) || defined(NXR_UI_APPKIT_METAL)
/**
 * @brief Match the decoded YUV matrix and range used by the AV software converter.
 * @param surface Native or rendering surface.
 * @return YUV conversion matrix selected for the source frame.
 */
SkYUVColorSpace ColorSpace(const Surface& surface) {
    const bool full = surface.full_range_;
    switch (surface.matrix_) {
    case Surface::Matrix::BT709:
        return full ? kRec709_Full_SkYUVColorSpace : kRec709_Limited_SkYUVColorSpace;
    case Surface::Matrix::FCC:
        return full ? kFCC_Full_SkYUVColorSpace : kFCC_Limited_SkYUVColorSpace;
    case Surface::Matrix::SMPTE240:
        return full ? kSMPTE240_Full_SkYUVColorSpace : kSMPTE240_Limited_SkYUVColorSpace;
    case Surface::Matrix::BT2020:
        if (surface.format_ == Surface::Format::P010) {
            return full ? kBT2020_10bit_Full_SkYUVColorSpace
                        : kBT2020_10bit_Limited_SkYUVColorSpace;
        }
        return full ? kBT2020_8bit_Full_SkYUVColorSpace : kBT2020_8bit_Limited_SkYUVColorSpace;
    default: return full ? kJPEG_Full_SkYUVColorSpace : kRec601_Limited_SkYUVColorSpace;
    }
}

/**
 * @brief Let the sampler rotate the source planes without a CPU pixel shuffle.
 * @param frame Frame supplied for presentation.
 * @return Plane layout and color information for Skia.
 */
SkYUVAInfo Describe(const AV::VideoFrame& frame) {
    const auto& surface = *frame.surface_;
    auto        origin  = kTopLeft_SkEncodedOrigin;
    switch (surface.rotation_) {
    case 90:  origin = kLeftBottom_SkEncodedOrigin; break;
    case 180: origin = kBottomRight_SkEncodedOrigin; break;
    case 270: origin = kRightTop_SkEncodedOrigin; break;
    }
    const auto config = surface.format_ == Surface::Format::I420 ? SkYUVAInfo::PlaneConfig::kY_U_V
                                                                 : SkYUVAInfo::PlaneConfig::kY_UV;
    return {
        {frame.width_, frame.height_},
        config,
        SkYUVAInfo::Subsampling::k420,
        ColorSpace(surface),
        origin
    };
}

/**
 * @brief Upload only the actual YUV planes, respecting decoder padding and odd dimensions.
 * @param context Context for the current operation.
 * @param surface Native or rendering surface.
 * @param info Metadata for the current operation.
 * @return Uploaded frame image, or null on failure.
 */
sk_sp<SkImage> Upload(GrDirectContext& context, const Surface& surface, const SkYUVAInfo& info) {
    SkISize    sizes[SkYUVAInfo::kMaxPlanes];
    SkPixmap   planes[SkYUVAInfo::kMaxPlanes];
    const int  count = info.planeDimensions(sizes);
    const bool wide  = surface.format_ == Surface::Format::P010;
    if (count != (surface.format_ == Surface::Format::I420 ? 3 : 2)) {
        return {};
    }
    for (int i = 0; i < count; ++i) {
        const bool uv    = i == 1 && count == 2;
        const auto type  = uv ? (wide ? kR16G16_unorm_SkColorType : kR8G8_unorm_SkColorType)
                              : (wide ? kR16_unorm_SkColorType : kGray_8_SkColorType);
        const auto plane = SkImageInfo::Make(sizes[i], type, kOpaque_SkAlphaType);
        if (!surface.planes_[i] || surface.strides_[i] <= 0 ||
            !plane.validRowBytes(surface.strides_[i])) {
            return {};
        }
        planes[i].reset(plane, surface.planes_[i], surface.strides_[i]);
    }
    return SkImages::TextureFromYUVAPixmaps(
        &context, SkYUVAPixmaps::FromExternalPixmaps(info, planes));
}
#endif

/**
 * @brief Retain immutable RGBA pixels inside a raster image without copying them.
 * @param frame Owned frame supplied by the AV reader.
 * @return Skia image sharing the decoded pixel buffer.
 */
sk_sp<SkImage> RetainImage(const AV::VideoFramePtr& frame) {
    if (!frame || frame->width_ <= 0 || frame->height_ <= 0 || frame->stride_ <= 0) {
        return nullptr;
    }
    const auto info = SkImageInfo::Make(
        frame->width_,
        frame->height_,
        kRGBA_8888_SkColorType,
        frame->opaque_ ? kOpaque_SkAlphaType : kUnpremul_SkAlphaType);
    const auto stride = static_cast<std::size_t>(frame->stride_);
    if (!info.validRowBytes(stride) || info.computeByteSize(stride) > frame->pixels_.size()) {
        return {};
    }
    auto owner = std::make_unique<AV::VideoFramePtr>(frame);
    auto bytes = SkData::MakeWithProc(
        frame->pixels_.data(),
        frame->pixels_.size(),
        [](const void*, void* context) { delete static_cast<AV::VideoFramePtr*>(context); },
        owner.get());
    if (!bytes) {
        return nullptr;
    }
    static_cast<void>(owner.release());
    return SkImages::RasterFromData(
        info, std::move(bytes), static_cast<std::size_t>(frame->stride_));
}

}  // namespace

/**
 * @brief Invalidate only the per-picture resources, keeping renderer negotiation intact.
 * @param frame Frame supplied for presentation.
 * @param refreshed Refreshed for frame.
 * @return True if the change to frame was accepted.
 */
bool VideoPresenter::SetFrame(AV::VideoFramePtr frame, bool refreshed) {
    if (frame_ == frame) {
        if (refreshed && refresh_) {
            /*
             * A cancelled seek can leave the old picture selected. Bound the next retry too.
             */
            refresh_ = false;
            return true;
        }
        return false;
    }
    if (!frame) {
        previous_.reset();
        texture_.reset();
    } else if (texture_) {
        previous_ = std::move(texture_);
    }
    retry_draw_ = refresh_ = false;
    raster_.reset();
    frame_ = std::move(frame);
    return true;
}

/**
 * @brief Keep the raster and device caches separate for offscreen paints and context loss.
 * @param canvas Canvas borrowed for the drawing operation.
 * @param status Status.
 * @param canRefresh Can refresh.
 * @return Image for this frame or a presentation error.
 */
AV::Result<sk_sp<SkImage>> VideoPresenter::Image(
    SkCanvas&             canvas,
    VideoPlaybackStatus&  status,
    [[maybe_unused]] bool canRefresh) {
    try {
        using Result = AV::Result<sk_sp<SkImage>>;
#if !defined(XOS_UI_APPKIT) || defined(NXR_UI_APPKIT_METAL)
        auto* context =
            GrAsDirectContext(PaintDeviceTransform::GetTarget(canvas).recordingContext());
        if (context && context->abandoned()) {
            /*
             * A lost GPU target cannot display a raster fallback. Keep the decoder surface for
             * re-import on the replacement device instead of triggering a pointless readback.
             */
            texture_.reset();
            previous_.reset();
            retry_draw_ = refresh_ = false;
            status.presentation_   = Path::NONE;
            return Result::Success({});
        }
        if (context && device_ != context->directContextID()) {
            texture_.reset();
            previous_.reset();
            attempts_   = 0;
            retry_draw_ = refresh_ = false;
            device_                = context->directContextID();
            auto* importer         = VideoImporter::Find(context);
            gpu_output_            = importer ? importer->Output()
                                     : policy_ == VideoPresentationPolicy::COMPATIBLE ? Output::YUV_PLANES
                                                                                      : Output::PRESENTATION;
        }

        /*
         * A CPU snapshot of the GPU picture must not change the decoder's ongoing policy.
         */
        if (context || (!texture_ && !retry_draw_ && !refresh_)) {
            output_ = context ? gpu_output_ : Output::RGBA;
        }
#else
        static_cast<void>(canvas);
        output_ = Output::RGBA;
#endif
        if (!frame_) {
            return Result::Success({});
        }
        const auto& surface      = frame_->surface_;
        bool        allowStaging = AllowsCpu();
        const auto  unsupported  = [&] {
            status.presentation_ = Path::NONE;
            return Result::Failure(
                {AV::Error::Code::UNSUPPORTED,
                 policy_ == VideoPresentationPolicy::DIRECT
                       ? "This window cannot sample the decoder surface directly"
                       : "This window cannot present the video without CPU staging"});
        };
        if (!AllowsCpu() && (!surface || surface->storage_ == Surface::Storage::CPU ||
                             (policy_ == VideoPresentationPolicy::DIRECT &&
                              (surface->storage_ == Surface::Storage::DXGI_SHARED ||
                               surface->storage_ == Surface::Storage::DXGI_RGBA)))) {
            return unsupported();
        }
#if !defined(XOS_UI_APPKIT) || defined(NXR_UI_APPKIT_METAL)
        const bool sharing =
            context && (gpu_output_ == Output::PRESENTATION || gpu_output_ == Output::SHARED_RGBA);
        if (context) {
            /*
             * A hardware picture must never take a round trip through host memory on a GPU window
             * unless the caller has explicitly requested compatible presentation.
             */
            allowStaging =
                policy_ == VideoPresentationPolicy::COMPATIBLE ||
                (policy_ == VideoPresentationPolicy::AUTO && status.hardware_device_.empty());
            retry_draw_ = false;

            /*
             * A different backend can re-export even a paused picture directly from the decoder.
             */
            const bool reexport =
                canRefresh && sharing && !status.hardware_device_.empty() &&
                (!surface || surface->requested_ != Output() || surface->export_busy_);
            if (reexport && !texture_ && (refresh_ || attempts_ < 3)) {
                if (!refresh_) {
                    ++attempts_;
                    refresh_ = true;
                }
                status.presentation_ = Path::NONE;
                return Result::Success(previous_);
            }
        }
        if (!allowStaging && (!surface || surface->storage_ == Surface::Storage::CPU)) {
            return unsupported();
        }
        if (context && surface && surface->format_ != Surface::Format::OTHER) {
            const bool cpu = surface->storage_ == Surface::Storage::CPU;
            if (!texture_ && gpu_output_ != Output::RGBA) {
                const auto info = Describe(*frame_);
                bool       busy = surface->export_busy_;
                if (cpu) {
                    texture_ = Upload(*context, *surface, info);
                } else if (sharing) {
                    if (auto* importer = VideoImporter::Find(context)) {
                        texture_ = importer->TryImport(surface, info);
                        busy |= importer->Busy();
                    }
                }
                if (!texture_ && busy && attempts_ < 3) {
                    ++attempts_;
                    retry_draw_          = true;
                    status.presentation_ = Path::NONE;
                    return Result::Success(previous_);
                }
                if (allowStaging && !texture_ && !busy) {
                    output_ = gpu_output_ = cpu ? Output::RGBA : Output::YUV_PLANES;
                }
            }
            if (texture_) {
                attempts_ = 0;
                previous_.reset();
                status.presentation_ = cpu ? Path::YUV_UPLOAD
                                       : (surface->storage_ == Surface::Storage::DXGI_SHARED ||
                                          surface->storage_ == Surface::Storage::DXGI_RGBA)
                                           ? Path::GPU_COPY
                                           : Path::SHARED_TEXTURE;
                return Result::Success(texture_);
            }
        }
        if (allowStaging && context && surface && surface->format_ == Surface::Format::OTHER) {
            output_ = gpu_output_ = Output::RGBA;
        }
#endif
        previous_.reset();
        if (!allowStaging) {
            return unsupported();
        }

        /*
         * Only a first paint or change of destination needs a late conversion.
         */
        if (!raster_) {
            auto pixels = frame_;
            if (surface) {
                auto converted = surface->ReadRgba();
                if (!converted) {
                    return Result::Failure(std::move(converted).GetError());
                }
                pixels = std::move(converted).GetValue();
            }
            raster_ = RetainImage(pixels);
            if (!raster_) {
                return Result::Failure({AV::Error::Code::DECODE, "Cannot present video pixels"});
            }
        }
        status.presentation_ = Path::RGBA;
        return Result::Success(raster_);
    } catch (const std::bad_alloc&) {
        return AV::Result<sk_sp<SkImage>>::Failure(
            {AV::Error::Code::INTERNAL, "Video allocation failed"});
    }
}

}  // namespace XOS::UI::Detail
#endif
