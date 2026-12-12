/**
 * @file video-encoder.cc
 * @brief Selects and initializes software and hardware encoders for MP4 output.
 */

#include "video-encoder.h"
#include "composition.h"
#include "operation.h"

#include <algorithm>
#include <array>
#include <string_view>

extern "C" {
#include <libavutil/hwcontext.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
}

namespace XOS::AV::Detail {
namespace {

// Keep the capability query and actual encoder negotiation on the same candidate lists.
constexpr std::array kHardwareEncoders{
    "h264_videotoolbox",
    "h264_nvenc",
    "h264_qsv",
    "h264_amf",
    "h264_vaapi",
    "h264_mf",
    "h264_mediacodec",
    "h264_v4l2m2m"};
constexpr std::array kSoftwareEncoders{"libx264", "libopenh264", "mpeg4"};

/**
 * @brief Determine whether the encoder advertises a hardware-backed codec.
 * @param codec Candidate codec descriptor.
 * @return True for a hardware or hybrid backend.
 */
bool IsHardware(const AVCodec& codec) {
    return (codec.capabilities & (AV_CODEC_CAP_HARDWARE | AV_CODEC_CAP_HYBRID)) != 0;
}

/**
 * @brief Choose a CPU input format or a supported explicit upload path.
 * @param codec Encoder whose accepted formats are queried.
 * @return Format used to submit frames, or AV_PIX_FMT_NONE when incompatible.
 */
AVPixelFormat SelectFormat(const AVCodec& codec) {
    const AVPixelFormat* formats = nullptr;
#if LIBAVCODEC_VERSION_MAJOR >= 62
    const void* supported = nullptr;
    if (avcodec_get_supported_config(
            nullptr, &codec, AV_CODEC_CONFIG_PIX_FORMAT, 0, &supported, nullptr) == 0) {
        formats = static_cast<const AVPixelFormat*>(supported);
    }
#else
    formats = codec.pix_fmts;
#endif
    if (!formats) {
        return AV_PIX_FMT_YUV420P;
    }
    constexpr std::array preferred{AV_PIX_FMT_YUV420P, AV_PIX_FMT_NV12, AV_PIX_FMT_VAAPI};
    for (const auto wanted : preferred) {
        for (const auto* format = formats; *format != AV_PIX_FMT_NONE; ++format) {
            if (*format == wanted) {
                return wanted;
            }
        }
    }
    return AV_PIX_FMT_NONE;
}

/**
 * @brief Prepare a VAAPI surface pool for encoders requiring GPU input.
 * @param encoder Encoder receiving a hardware frames context.
 * @return FFmpeg result code.
 */
int OpenVaapi(AVCodecContext& encoder) {
    auto result =
        av_hwdevice_ctx_create(&encoder.hw_device_ctx, AV_HWDEVICE_TYPE_VAAPI, nullptr, nullptr, 0);
    if (result < 0) {
        return result;
    }
    encoder.hw_frames_ctx = av_hwframe_ctx_alloc(encoder.hw_device_ctx);
    if (!encoder.hw_frames_ctx) {
        return AVERROR(ENOMEM);
    }
    auto* frames      = reinterpret_cast<AVHWFramesContext*>(encoder.hw_frames_ctx->data);
    frames->format    = AV_PIX_FMT_VAAPI;
    frames->sw_format = AV_PIX_FMT_NV12;
    frames->width     = encoder.width;
    frames->height    = encoder.height;
    return av_hwframe_ctx_init(encoder.hw_frames_ctx);
}

}  // namespace

/**
 * @brief Check whether one of the supported encoder backends is compiled.
 * @param format Output container requiring encoded video.
 * @return True if at least one compatible encoder is registered.
 */
bool HasVideoEncoder(const AVOutputFormat& format) noexcept {
    const auto available = [&](const char* name) {
        const auto* codec = avcodec_find_encoder_by_name(name);
        return codec && SelectFormat(*codec) != AV_PIX_FMT_NONE &&
               avformat_query_codec(&format, codec->id, FF_COMPLIANCE_NORMAL) != 0;
    };
    return std::any_of(kHardwareEncoders.begin(), kHardwareEncoders.end(), available) ||
           std::any_of(kSoftwareEncoders.begin(), kSoftwareEncoders.end(), available);
}

/**
 * @brief Open a compatible encoder with configured startup fallback.
 * @param format Output container format.
 * @param width Even output width in pixels.
 * @param height Even output height in pixels.
 * @param settings Encoding policy, frame rate, and bitrate.
 * @return Open encoder.
 */
XOS::Detail::FfmpegPtr<AVCodecContext, avcodec_free_context> OpenVideoEncoder(
    const AVOutputFormat&      format,
    int                        width,
    int                        height,
    const CompositionSettings& settings) {
    if (width < 2 || height < 2 || (width % 2) || (height % 2) || settings.frame_rate_ < 1 ||
        settings.frame_rate_ > 120 || settings.video_bit_rate_ <= 0 ||
        av_image_check_size(width, height, 0, nullptr) < 0) {
        throw Error{
            Error::Code::INVALID_ARGUMENT, "Invalid video encoder dimensions, rate or bitrate"};
    }
    using Encoder         = XOS::Detail::FfmpegPtr<AVCodecContext, avcodec_free_context>;
    auto       openStatus = AVERROR(ENOSYS);  // Diagnostic from the most recent compatible encoder.
    const auto open       = [&](const char* name) -> Encoder {
        CheckStop(settings.control_.stop_);
        const auto* codec = avcodec_find_encoder_by_name(name);
        if (!codec || codec->type != AVMEDIA_TYPE_VIDEO ||
            avformat_query_codec(&format, codec->id, FF_COMPLIANCE_NORMAL) == 0 ||
            (settings.encode_acceleration_ == Acceleration::REQUIRED && !IsHardware(*codec)) ||
            (settings.encode_acceleration_ == Acceleration::SOFTWARE && IsHardware(*codec))) {
            return {};
        }
        const auto pixelFormat = SelectFormat(*codec);
        if (pixelFormat == AV_PIX_FMT_NONE) {
            return {};
        }
        Encoder encoder(avcodec_alloc_context3(codec));
        if (!encoder) {
            throw std::bad_alloc();
        }
        encoder->width               = width;
        encoder->height              = height;
        encoder->pix_fmt             = pixelFormat;
        encoder->time_base           = {1, settings.frame_rate_};
        encoder->framerate           = {settings.frame_rate_, 1};
        encoder->sample_aspect_ratio = {1, 1};
        encoder->bit_rate            = settings.video_bit_rate_;
        encoder->gop_size            = settings.frame_rate_ * 2;
        encoder->colorspace          = AVCOL_SPC_BT709;
        encoder->color_range         = AVCOL_RANGE_MPEG;
        encoder->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        if (pixelFormat == AV_PIX_FMT_VAAPI) {
            openStatus = OpenVaapi(*encoder);
            if (openStatus < 0) {
                return {};
            }
        }
        if (std::string_view(name) == "h264_mf") {
            // Media Foundation also ships software transforms. Select hardware explicitly.
            openStatus = av_opt_set_int(encoder->priv_data, "hw_encoding", 1, 0);
            if (openStatus < 0) {
                return {};
            }
        }
        openStatus = avcodec_open2(encoder.get(), codec, nullptr);
        return openStatus >= 0 ? std::move(encoder) : Encoder{};
    };
    if (!settings.video_encoder_.empty()) {
        if (auto encoder = open(settings.video_encoder_.c_str())) {
            return encoder;
        }
        Check(
            openStatus,
            openStatus == AVERROR(ENOSYS) ? Error::Code::UNSUPPORTED : Error::Code::ENCODE,
            "Open the requested MP4 encoder");
    }
    if (settings.encode_acceleration_ != Acceleration::SOFTWARE) {
        for (const auto* name : kHardwareEncoders) {
            if (auto encoder = open(name)) {
                return encoder;
            }
        }
    }
    if (settings.encode_acceleration_ == Acceleration::REQUIRED) {
        throw Error{Error::Code::UNSUPPORTED, "No hardware MP4 encoder can open these settings"};
    }
    for (const auto* name : kSoftwareEncoders) {
        if (auto encoder = open(name)) {
            return encoder;
        }
    }
    Check(
        openStatus,
        openStatus == AVERROR(ENOSYS) ? Error::Code::UNSUPPORTED : Error::Code::ENCODE,
        "Open an MP4 video encoder");
    throw Error{Error::Code::INTERNAL, "No MP4 encoder was initialized"};
}

/**
 * @brief Get the CPU pixel format expected before optional upload.
 * @param encoder Open video encoder.
 * @return Software input pixel format.
 */
AVPixelFormat UploadFormat(const AVCodecContext& encoder) noexcept {
    if (!encoder.hw_frames_ctx) {
        return encoder.pix_fmt;
    }
    const auto* frames = reinterpret_cast<const AVHWFramesContext*>(encoder.hw_frames_ctx->data);
    return frames->sw_format;
}

}  // namespace XOS::AV::Detail

namespace XOS::AV {

/**
 * @brief Test whether hardware supports initializing an MP4 encoder with these settings.
 * @param settings Encoding dimensions, frame rate, bitrate and optional codec.
 * @return Name of a usable hardware encoder, or an empty value.
 */
Result<std::optional<std::string>> Composition::ProbeHardware(const CompositionSettings& settings) {
    return Detail::Run(Error::Code::ENCODE, [&]() -> std::optional<std::string> {
        auto options                 = settings;
        options.encode_acceleration_ = Acceleration::REQUIRED;
        const auto* format           = av_guess_format("mp4", nullptr, nullptr);
        if (!format) {
            throw Error{Error::Code::UNSUPPORTED, "The FFmpeg SDK has no MP4 muxer"};
        }
        const auto width  = options.width_ == 0 ? 1920 : options.width_;
        const auto height = options.height_ == 0 ? 1080 : options.height_;
        try {
            auto encoder = Detail::OpenVideoEncoder(*format, width, height, options);
            return encoder->codec->name;
        } catch (const Error& error) {
            if (error.code_ == Error::Code::UNSUPPORTED || error.code_ == Error::Code::ENCODE) {
                return std::nullopt;
            }
            throw;
        }
    });
}

}  // namespace XOS::AV
