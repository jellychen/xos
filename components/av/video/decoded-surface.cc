/**
 * @file decoded-surface.cc
 * @brief Preserves decoder planes and isolates explicit readback for CPU fallback.
 */

#include "decoded-surface.h"
#include "frame-layout.h"
#include "operation.h"
#if __has_include(<libavutil/hwcontext_drm.h>)
#include "linux/dma-buf-plane.h"
#endif

#include <cstring>
#include <utility>

extern "C" {
#if defined(XOS_AV_MEDIACODEC)
#include <libavcodec/mediacodec.h>
#endif
#include <libavutil/hwcontext.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixdesc.h>
}

namespace XOS::AV::Detail {

#if __has_include(<libavutil/hwcontext_drm.h>)
/**
 * @brief Recognize a native DRM frame even without an FFmpeg hardware frames context.
 * @param frame Retained DRM PRIME descriptor.
 * @return Validated storage type or an unknown hardware layout.
 */
AVPixelFormat DmaBufPlane::Layout(const AVFrame& frame) {
    if (!frame.data[0] || !frame.extended_data || frame.extended_data[0] != frame.data[0]) {
        throw Error{Error::Code::DECODE, "Missing DRM video descriptor"};
    }
    const auto* owner   = av_frame_get_plane_buffer(&frame, 0);
    const auto  address = reinterpret_cast<std::uintptr_t>(frame.data[0]);
    const auto  base    = owner ? reinterpret_cast<std::uintptr_t>(owner->data) : 0;
    if (!base || address < base || address % alignof(AVDRMFrameDescriptor) ||
        owner->size < sizeof(AVDRMFrameDescriptor) ||
        address - base > owner->size - sizeof(AVDRMFrameDescriptor)) {
        throw Error{Error::Code::DECODE, "Invalid DRM video descriptor bounds"};
    }
    DmaBufPlane plane;
    for (const bool wide : {false, true}) {
        if (plane.Read(frame.data[0], 0, frame.width, frame.height, wide) &&
            plane.Read(
                frame.data[0],
                1,
                frame.width / 2 + frame.width % 2,
                frame.height / 2 + frame.height % 2,
                wide)) {
            return wide ? AV_PIX_FMT_P010 : AV_PIX_FMT_NV12;
        }
    }
    return AV_PIX_FMT_NONE;
}
#endif

namespace {
/**
 * @brief Map source matrix coefficients to swscale's supported matrices.
 * @param space Color matrix advertised by a decoded frame.
 * @return Identifier understood by sws_getCoefficients().
 */
int ColorMatrix(AVColorSpace space) {
    switch (space) {
    case AVCOL_SPC_BT709:      return SWS_CS_ITU709;
    case AVCOL_SPC_FCC:        return SWS_CS_FCC;
    case AVCOL_SPC_SMPTE240M:  return SWS_CS_SMPTE240M;
    case AVCOL_SPC_BT2020_NCL:
    case AVCOL_SPC_BT2020_CL:  return SWS_CS_BT2020;
    default:                   return SWS_CS_DEFAULT;
    }
}

/**
 * @brief Orient packed pixels for display using a cardinal rotation.
 * @param image Original packed pixels.
 * @param angle Counterclockwise rotation in degrees.
 */
void Orient(VideoFrame& image, int angle) {
    if (angle == 0) {
        return;
    }
    auto       pixels = std::move(image.pixels_);
    const auto width  = image.width_;
    const auto height = image.height_;
    if (angle != 180) {
        std::swap(image.width_, image.height_);
    }
    image.stride_ = image.width_ * 4;
    image.pixels_.resize(pixels.size());
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const auto destX  = angle == 90 ? y : angle == 180 ? width - 1 - x : height - 1 - y;
            const auto destY  = angle == 90 ? width - 1 - x : angle == 180 ? height - 1 - y : x;
            const auto dest   = static_cast<std::size_t>(destY) * image.stride_ + destX * 4;
            const auto source = (static_cast<std::size_t>(y) * width + x) * 4;
            std::memcpy(image.pixels_.data() + dest, pixels.data() + source, 4);
        }
    }
}

}  // namespace

/**
 * @brief Validate a 4:2:0 layout before retaining its buffers.
 * @param picture Software planes or a native decoder surface.
 * @param rotation Display rotation.
 * @param output Desired storage policy.
 * @param converter Reusable state owned by the reader.
 * @param image Destination already populated with coded size and timing.
 * @return False when this frame needs the general color converter.
 */
bool DecodedSurface::Share(
    const AVFrame&                   picture,
    int                              rotation,
    FrameOutput                      output,
    VideoFrame&                      image,
    [[maybe_unused]] VideoConverter& converter) {
    if (output == FrameOutput::RGBA) {
        return false;
    }
    auto        format     = static_cast<AVPixelFormat>(picture.format);
    const auto* descriptor = av_pix_fmt_desc_get(format);
    const bool  native =
        picture.hw_frames_ctx || (descriptor && (descriptor->flags & AV_PIX_FMT_FLAG_HWACCEL));
    if (output == FrameOutput::DIRECT && !native) {
        throw Error{Error::Code::UNSUPPORTED, "The decoder did not produce a hardware frame"};
    }
    if (!picture.buf[0]) {
        if (native && output != FrameOutput::YUV_PLANES) {
            throw Error{Error::Code::UNSUPPORTED, "Decoder cannot retain a native frame"};
        }
        return false;
    }
    if (native && output == FrameOutput::YUV_PLANES) {
        return false;
    }
    if (picture.hw_frames_ctx) {
        format = reinterpret_cast<const AVHWFramesContext*>(picture.hw_frames_ctx->data)->sw_format;
    }
#if __has_include(<libavutil/hwcontext_drm.h>)
    if (picture.format == AV_PIX_FMT_DRM_PRIME) {
        format = DmaBufPlane::Layout(picture);
    }
#endif
    Format layout;
    switch (format) {
    case AV_PIX_FMT_YUV420P:
    case AV_PIX_FMT_YUVJ420P: layout = Format::I420; break;
    case AV_PIX_FMT_NV12:     layout = Format::NV12; break;
    case AV_PIX_FMT_P010:     layout = Format::P010; break;
    default:
        if (!native) {
            return false;
        }
        layout = Format::OTHER;
    }
    auto surface        = std::make_shared<DecodedSurface>();
    surface->requested_ = output;
    if (native) {
        surface->storage_ = Storage::HARDWARE;
        if (picture.format == AV_PIX_FMT_VIDEOTOOLBOX && picture.data[3]) {
            surface->storage_       = Storage::CORE_VIDEO;
            surface->native_handle_ = picture.data[3];
#if defined(XOS_AV_MEDIACODEC)
        } else if (picture.format == AV_PIX_FMT_MEDIACODEC && picture.data[3]) {
            surface->storage_       = Storage::MEDIA_CODEC;
            surface->native_handle_ = picture.data[3];
#endif
        } else if (picture.format == AV_PIX_FMT_D3D11 && picture.data[0]) {
            surface->storage_       = Storage::D3D11;
            surface->native_handle_ = picture.data[0];
            surface->array_slice_   = reinterpret_cast<std::uintptr_t>(picture.data[1]);
#if defined(XOS_AV_D3D11_SHARE)
            if (output == FrameOutput::SHARED_RGBA) {
                surface->shared_ = ShareRgbaPicture(
                    converter.rgba_bridge_, picture, rotation, surface->export_busy_);
                if (surface->shared_) {
                    surface->storage_       = Storage::DXGI_RGBA;
                    surface->native_handle_ = surface->shared_.get();
                    surface->array_slice_   = 0;
                }
            } else if (output == FrameOutput::PRESENTATION) {
                surface->shared_ =
                    ShareD3D11Picture(converter.shared_pictures_, picture, surface->export_busy_);
                if (surface->shared_) {
                    surface->storage_       = Storage::DXGI_SHARED;
                    surface->native_handle_ = surface->shared_.get();
                    surface->array_slice_   = 0;
                }
            }
#endif
        } else if (picture.format == AV_PIX_FMT_DRM_PRIME && picture.data[0]) {
            surface->storage_       = Storage::DRM_PRIME;
            surface->native_handle_ = picture.data[0];
        } else if (
            picture.format == AV_PIX_FMT_VAAPI && picture.hw_frames_ctx &&
            (output == FrameOutput::PRESENTATION || output == FrameOutput::DIRECT)) {
            // Export on the decoder thread. Never request a staging copy for a GPU import.
            surface->mapped_.reset(av_frame_alloc());
            if (surface->mapped_) {
                surface->mapped_->format = AV_PIX_FMT_DRM_PRIME;
                if (av_hwframe_map(
                        surface->mapped_.get(),
                        &picture,
                        AV_HWFRAME_MAP_READ | AV_HWFRAME_MAP_DIRECT) >= 0) {
                    surface->storage_       = Storage::DRM_PRIME;
                    surface->native_handle_ = surface->mapped_->data[0];
                } else {
                    surface->mapped_.reset();
                }
            }
        }
    } else {
        const int count = layout == Format::I420 ? 3 : 2;
        for (int i = 0; i < count; ++i) {
            const int required = av_image_get_linesize(format, picture.width, i);
            if (!picture.data[i] || required <= 0 || picture.linesize[i] < required) {
                return false;
            }
            surface->planes_[i]  = picture.data[i];
            surface->strides_[i] = picture.linesize[i];
        }
    }
    switch (ColorMatrix(picture.colorspace)) {
    case SWS_CS_ITU709:    surface->matrix_ = Matrix::BT709; break;
    case SWS_CS_BT2020:    surface->matrix_ = Matrix::BT2020; break;
    case SWS_CS_FCC:       surface->matrix_ = Matrix::FCC; break;
    case SWS_CS_SMPTE240M: surface->matrix_ = Matrix::SMPTE240; break;
    default:               surface->matrix_ = Matrix::BT601; break;
    }
    surface->full_range_ = picture.color_range == AVCOL_RANGE_JPEG || format == AV_PIX_FMT_YUVJ420P;
    surface->format_     = layout;
    surface->rotation_   = rotation;
    surface->timestamp_  = image.timestamp_;
    surface->duration_   = image.duration_;
    surface->frame_.reset(av_frame_clone(&picture));
    if (!surface->frame_) {
        throw std::bad_alloc();
    }
    if (rotation == 90 || rotation == 270) {
        std::swap(image.width_, image.height_);
    }
    image.opaque_  = layout != Format::OTHER;
    image.surface_ = std::move(surface);
    return true;
}

/** @brief Prefer native storage, then CPU planes, then the general RGBA path. */
VideoFramePtr DecodedSurface::MakeFrame(
    const AVFrame&  frame,
    MediaTime       time,
    MediaTime       duration,
    int             rotation,
    FrameOutput     output,
    VideoConverter& converter) {
    const auto  width        = frame.width;
    const auto  height       = frame.height;
    const auto* sourceFormat = av_pix_fmt_desc_get(static_cast<AVPixelFormat>(frame.format));
    if (!sourceFormat || (rotation != 0 && rotation != 90 && rotation != 180 && rotation != 270)) {
        throw Error{Error::Code::DECODE, "Invalid decoded picture format or orientation"};
    }
    if (frame.hw_frames_ctx) {
        const auto& ref = *frame.hw_frames_ctx;
        if (!ref.data || ref.size < sizeof(AVHWFramesContext)) {
            throw Error{Error::Code::DECODE, "Invalid hardware frames context"};
        }
        const auto* frames = reinterpret_cast<const AVHWFramesContext*>(ref.data);
        if (!frames->device_ctx || frames->format != frame.format ||
            !(sourceFormat->flags & AV_PIX_FMT_FLAG_HWACCEL)) {
            throw Error{Error::Code::DECODE, "Inconsistent hardware frame type"};
        }
    } else if (!(sourceFormat->flags & AV_PIX_FMT_FLAG_HWACCEL) && !ValidFrameLayout(frame)) {
        throw Error{Error::Code::DECODE, "Invalid decoded video plane bounds"};
    }
    const int bytes = av_image_get_buffer_size(AV_PIX_FMT_RGBA, width, height, 1);
    Check(bytes, Error::Code::DECODE, "Check decoded image dimensions");
    auto image        = std::make_shared<VideoFrame>();
    image->width_     = width;
    image->height_    = height;
    image->timestamp_ = time;
    image->duration_  = duration;
    if (Share(frame, rotation, output, *image, converter)) {
        return image;
    }

    XOS::Detail::FfmpegPtr<AVFrame, av_frame_free> downloaded;
    const auto*                                    picture = &frame;
    if (!frame.hw_frames_ctx && (sourceFormat->flags & AV_PIX_FMT_FLAG_HWACCEL)) {
        throw Error{Error::Code::UNSUPPORTED, "This hardware frame has no CPU readback path"};
    }
    if (frame.hw_frames_ctx) {
        downloaded.reset(av_frame_alloc());
        if (!downloaded) {
            throw std::bad_alloc();
        }
        // Core Video can expose existing CPU-addressable planes without a separate download.
        const bool mapped =
            frame.format == AV_PIX_FMT_VIDEOTOOLBOX &&
            av_hwframe_map(downloaded.get(), &frame, AV_HWFRAME_MAP_READ | AV_HWFRAME_MAP_DIRECT) >=
                0;
        if (!mapped) {
            av_frame_unref(downloaded.get());
            const int status = av_hwframe_transfer_data(downloaded.get(), &frame, 0);
            Check(
                status,
                status == AVERROR(ENOSYS) ? Error::Code::UNSUPPORTED : Error::Code::DECODE,
                "Download hardware video frame");
        }
        if (downloaded->width != width || downloaded->height != height ||
            !ValidFrameLayout(*downloaded, mapped)) {
            throw Error{Error::Code::DECODE, "Invalid hardware video plane bounds"};
        }
        Check(
            av_frame_copy_props(downloaded.get(), &frame),
            Error::Code::DECODE,
            "Copy hardware video frame metadata");
        picture = downloaded.get();
        if (output != FrameOutput::RGBA &&
            Share(*picture, rotation, FrameOutput::YUV_PLANES, *image, converter)) {
            return image;
        }
    }
    image->stride_          = width * 4;
    const auto  format      = static_cast<AVPixelFormat>(picture->format);
    const auto* pixelFormat = av_pix_fmt_desc_get(format);
    image->opaque_          = pixelFormat && (pixelFormat->flags & AV_PIX_FMT_FLAG_ALPHA) == 0;
    image->pixels_.resize(static_cast<std::size_t>(bytes) + AV_INPUT_BUFFER_PADDING_SIZE);

    auto& scaler = converter.scaler_;
    scaler.reset(sws_getCachedContext(
        scaler.release(),
        width,
        height,
        format,
        width,
        height,
        AV_PIX_FMT_RGBA,
        SWS_BILINEAR,
        nullptr,
        nullptr,
        nullptr));
    if (!scaler) {
        throw Error{Error::Code::UNSUPPORTED, "Cannot convert decoded video to RGBA"};
    }
    const auto* matrix = sws_getCoefficients(ColorMatrix(picture->colorspace));
    Detail::Check(
        sws_setColorspaceDetails(
            scaler.get(),
            matrix,
            picture->color_range == AVCOL_RANGE_JPEG,
            matrix,
            1,
            0,
            1 << 16,
            1 << 16),
        Error::Code::DECODE,
        "Configure decoded video color");
    std::uint8_t* rows[4]    = {image->pixels_.data()};
    const int     strides[4] = {image->stride_};
    const int     converted =
        sws_scale(scaler.get(), picture->data, picture->linesize, 0, height, rows, strides);
    Detail::Check(converted, Error::Code::DECODE, "Convert decoded video");
    if (converted != height) {
        throw Error{Error::Code::DECODE, "Incomplete video color conversion"};
    }
    Orient(*image, rotation);
    return image;
}

#if defined(XOS_AV_MEDIACODEC)
/** @brief Render only the selected output. The decoder discards skipped buffers on unref. */
Result<> DecodedSurface::PresentToSurface() const {
    if (storage_ != Storage::MEDIA_CODEC || !frame_ || !frame_->data[3]) {
        return VideoSurface::PresentToSurface();
    }
    if (submitted_.test_and_set()) {
        return Result<>::Failure({Error::Code::INVALID_ARGUMENT, "Picture already submitted"});
    }
    return Run(Error::Code::OUTPUT, [&] {
        auto* buffer = reinterpret_cast<AVMediaCodecBuffer*>(frame_->data[3]);
        Check(
            av_mediacodec_release_buffer(buffer, 1),
            Error::Code::OUTPUT,
            "Present MediaCodec frame");
    });
}
#endif

/** @brief Convert independently of the decoder and its worker's cached scaler. */
Result<VideoFramePtr> DecodedSurface::ReadRgba() const {
    return Run(Error::Code::DECODE, [&] {
        VideoConverter converter;
        return MakeFrame(*frame_, timestamp_, duration_, rotation_, FrameOutput::RGBA, converter);
    });
}

}  // namespace XOS::AV::Detail
