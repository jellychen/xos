/**
 * @file video-reader.cc
 * @brief Implements keyframe seeking, presentation-order decoding, and RGBA conversion.
 */

#include "video-reader.h"
#include "media-input.h"
#include "operation.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <thread>
#include <utility>

extern "C" {
#include <libavutil/display.h>
#include <libavutil/imgutils.h>
#include <libavutil/hwcontext.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
}

namespace XOS::AV {
namespace {

/**
 * @brief Read a stream's cardinal display rotation.
 * @param stream Selected video stream.
 * @return Counterclockwise rotation normalized to 0, 90, 180, or 270 degrees.
 */
int Rotation(const AVStream& stream) {
    const auto* sideData = av_packet_side_data_get(
        stream.codecpar->coded_side_data,
        stream.codecpar->nb_coded_side_data,
        AV_PKT_DATA_DISPLAYMATRIX);
    std::array<std::int32_t, 9> matrix{};
    if (!sideData || sideData->size < sizeof(matrix)) {
        return 0;
    }
    std::memcpy(matrix.data(), sideData->data, sizeof(matrix));
    const auto angle = av_display_rotation_get(matrix.data());
    return std::isfinite(angle) ? (static_cast<int>(std::lround(angle / 90.0)) * 90 + 360) % 360
                                : 0;
}

/**
 * @brief Read metadata shared by the file inspector and playback decoder.
 * @param input Open demuxer.
 * @param video Selected video stream.
 * @return Video and paired audio metadata.
 */
VideoInfo ReadVideoInfo(const Detail::MediaInput& input, AVStream& video) {
    const auto* parameters = video.codecpar;
    const auto  rate       = av_guess_frame_rate(input.Format(), &video, nullptr);
    VideoInfo   info;
    info.track_      = video.index;
    info.width_      = parameters->width;
    info.height_     = parameters->height;
    info.rotation_   = Rotation(video);
    info.frame_rate_ = rate.num > 0 && rate.den > 0 ? av_q2d(rate) : 0.0;
    info.codec_      = avcodec_get_name(parameters->codec_id);
    if (const auto duration = Detail::TrackDuration(video)) {
        info.duration_ = MediaTime(av_sat_add64(input.Start(video).count(), duration->count()));
    } else if (input.Format()->duration > 0) {
        info.duration_ = MediaTime(input.Format()->duration);
    }
    if (const auto* audio = input.Find(AVMEDIA_TYPE_AUDIO)) {
        info.audio_track_    = audio->index;
        info.audio_start_    = input.Start(*audio);
        info.audio_duration_ = Detail::TrackDuration(*audio);
    }
    return info;
}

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
 * @brief Owns the decoder and retains a current frame and at most one future frame.
 */
class VideoReader::Impl final {
public:

    /**
     * @brief Probe the container and initialize the decoder.
     * @param source Owned input description.
     * @param options Track, acceleration, and lifetime cancellation settings.
     * @param operation Token scoped to the current preview request.
     */
    Impl(const MediaSource& source, const VideoDecodeOptions& options, Common::StopToken operation)
        : input_(source, options.stop_, operation),
          stream_(input_.Find(AVMEDIA_TYPE_VIDEO, options.track_)),
          acceleration_(options.acceleration_) {
        if (!stream_) {
            throw Error{Error::Code::NO_TRACK, "The source has no video track"};
        }
        auto*       parameters = stream_->codecpar;
        const auto* type       = avcodec_find_decoder(parameters->codec_id);
        if (!type) {
            throw Error{Error::Code::UNSUPPORTED, "No decoder for the selected video codec"};
        }
        if (!current_ || !next_ || !packet_) {
            throw std::bad_alloc();
        }
        OpenDecoder(*type, options.device_);
        Detail::CheckStop(operation);

        info_      = ReadVideoInfo(input_, *stream_);
        nominal_   = info_.frame_rate_ > 0 ? MediaTime(std::max<std::int64_t>(
                                               1, std::llround(AV_TIME_BASE / info_.frame_rate_)))
                                           : MediaTime(33333);
        next_time_ = input_.Start(*stream_);
    }

    /**
     * @brief Return the selected source metadata.
     * @return Borrowed metadata.
     */
    const VideoInfo& Info() const noexcept {
        return info_;
    }

    /**
     * @brief Consume the lookahead or decode the next frame.
     * @return Converted frame, or null once the stream ends.
     */
    VideoFramePtr Read() {
        input_.SetOperationStop({});
        if (rewind_needed_) {
            Reset(MediaTime{});
        }
        if (!LoadNext()) {
            return {};
        }
        Advance();
        return Image();
    }

    /**
     * @brief Find the latest picture at or before the given timestamp.
     * @param time Nonnegative time relative to the input origin.
     * @param operation Cancellation observed during demux reads and seeks.
     * @return Shared converted image when one covers the requested position.
     */
    VideoFramePtr FrameAt(MediaTime time, Common::StopToken operation, bool scrubbing = false) {
        if (time < MediaTime::zero()) {
            throw Error{Error::Code::INVALID_ARGUMENT, "Video time must be nonnegative"};
        }
        Detail::CheckStop(operation);
        input_.SetOperationStop(operation);
        const auto seekTime =
            info_.duration_
                ? std::min(time, std::max(MediaTime(1), *info_.duration_) - MediaTime(1))
                : time;
        const auto cursor   = std::max(next_time_, MediaTime::zero());
        const auto distance = seekTime - cursor;
        if (rewind_needed_ || (has_current_ && time < current_time_) ||
            (indexed_seek_ && !eof_ &&
             (distance > std::chrono::seconds(2) ||
              (scrubbing && distance > std::chrono::milliseconds(180) &&
               input_.HasKeyframeBetween(*stream_, cursor, seekTime))))) {
            Reset(seekTime);
        }
        // Keep one decoded future frame so time queries preserve the frame's display interval.
        while (LoadNext() && next_time_ <= time) {
            Detail::CheckStop(operation);
            Advance();
        }
        return has_current_ && current_time_ <= time ? Image() : VideoFramePtr{};
    }

    /**
     * @brief Detect that all pictures have been decoded.
     * @return True once the decoder is drained and no lookahead is pending.
     */
    bool AtEnd() const noexcept {
        return eof_ && !has_next_;
    }

    /** @brief Reset demux state before reading after an interrupted preview. */
    void RecoverAfterInterruptedRead() noexcept {
        rewind_needed_ = true;
    }

private:

    /**
     * @brief Open the decoder, retrying with a fresh software context on startup failure.
     * @param codec Selected FFmpeg decoder.
     * @param device Requested device type or an empty value for automatic selection.
     */
    void OpenDecoder(const AVCodec& codec, const std::string& device) {
        const auto initialize = [&] {
            decoder_.reset(avcodec_alloc_context3(&codec));
            if (!decoder_) {
                throw std::bad_alloc();
            }
            Detail::Check(
                avcodec_parameters_to_context(decoder_.get(), stream_->codecpar),
                Error::Code::DECODE,
                "Configure video decoder");
            decoder_->pkt_timebase = stream_->time_base;
        };
        const auto useSoftwareThreads = [&] {
            // Bound the codec's frame queue, especially when several views are open.
            const auto pixels = static_cast<std::int64_t>(decoder_->width) * decoder_->height;
            const auto limit  = pixels >= 3840 * 2160 || pixels < 640 * 360 ? 4u : 8u;
            decoder_->thread_count =
                static_cast<int>(std::clamp(std::thread::hardware_concurrency(), 1u, limit));
        };
        initialize();
        ConfigureHardware(codec, device);
        if (!decoder_->hw_device_ctx) {
            useSoftwareThreads();
        }
        auto status = avcodec_open2(decoder_.get(), &codec, nullptr);
        if (status < 0 && decoder_->hw_device_ctx && acceleration_ == Acceleration::AUTO) {
            initialize();
            useSoftwareThreads();
            status = avcodec_open2(decoder_.get(), &codec, nullptr);
        }
        Detail::Check(
            status,
            acceleration_ == Acceleration::REQUIRED ? Error::Code::UNSUPPORTED
                                                    : Error::Code::DECODE,
            "Open video decoder");
    }

    /**
     * @brief Select the first available hardware device supported by this decoder.
     * @param codec FFmpeg decoder to configure.
     * @param requested FFmpeg device type, or an empty value for platform preferences.
     */
    void ConfigureHardware(const AVCodec& codec, const std::string& requested) {
        if (acceleration_ == Acceleration::SOFTWARE) {
            return;
        }
        constexpr std::array backends{
            "videotoolbox",
            "d3d11va",
            "d3d12va",
            "dxva2",
            "vaapi",
            "cuda",
            "qsv",
            "vulkan",
            "mediacodec",
            "drm"};
        const auto configure = [&](const char* name) {
            const auto type = av_hwdevice_find_type_by_name(name);
            if (type == AV_HWDEVICE_TYPE_NONE) {
                return false;
            }
            for (int index = 0; const auto* config = avcodec_get_hw_config(&codec, index);
                 ++index) {
                if (config->device_type != type ||
                    !(config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX)) {
                    continue;
                }
                if (av_hwdevice_ctx_create(&decoder_->hw_device_ctx, type, nullptr, nullptr, 0) ==
                    0) {
                    hw_format_           = config->pix_fmt;
                    hw_device_           = av_hwdevice_get_type_name(type);
                    decoder_->get_format = ChooseFormat;
                    decoder_->opaque     = this;
                    return true;
                }
                break;
            }
            return false;
        };
        const auto found = requested.empty()
                               ? std::any_of(backends.begin(), backends.end(), configure)
                               : configure(requested.c_str());
        if (!found && acceleration_ == Acceleration::REQUIRED) {
            throw Error{
                Error::Code::UNSUPPORTED, "No hardware decoder is available for this video"};
        }
    }

    /**
     * @brief Choose the configured hardware pixel format, or the decoder's software format.
     * @param context Decoder carrying the negotiated device.
     * @param formats Null-sentinel-terminated list offered by FFmpeg.
     * @return Selected pixel format or AV_PIX_FMT_NONE in strict mode.
     */
    static AVPixelFormat ChooseFormat(AVCodecContext* context, const AVPixelFormat* formats) {
        auto& reader = *static_cast<Impl*>(context->opaque);
        for (auto* format = formats; *format != AV_PIX_FMT_NONE; ++format) {
            if (*format == reader.hw_format_) {
                return *format;
            }
        }
        if (reader.acceleration_ == Acceleration::REQUIRED) {
            reader.hardware_rejected_.store(true, std::memory_order_relaxed);
            return AV_PIX_FMT_NONE;
        }
        return avcodec_default_get_format(context, formats);
    }

    /**
     * @brief Translate codec failures, including rejection of a required hardware format.
     * @param status FFmpeg result code.
     * @param operation Diagnostic describing the attempted operation.
     */
    void CheckDecode(int status, const char* operation) const {
        if (status < 0 && hardware_rejected_.load(std::memory_order_relaxed)) {
            throw Error{Error::Code::UNSUPPORTED, "The hardware decoder rejected the video format"};
        }
        Detail::Check(status, Error::Code::DECODE, operation);
    }

    /**
     * @brief Seek by index or restart elementary streams from their first packet.
     * @param time Container-relative position to seek toward.
     */
    void Reset(MediaTime time) {
        const bool tryIndex = indexed_seek_ && !rewind_needed_;
        rewind_needed_      = true;
        bool positioned     = false;
        if (tryIndex) {
            try {
                input_.Seek(*stream_, time);
                positioned = true;
            } catch (const Error& error) {
                if (error.code_ != Error::Code::INPUT) {
                    throw;
                }
                // Some locally readable streams cannot seek by timestamp.
                indexed_seek_ = false;
            }
        }
        if (!positioned) {
            input_.Restart();
            stream_ = nullptr;
            stream_ = input_.Find(AVMEDIA_TYPE_VIDEO, info_.track_);
            if (!stream_) {
                throw Error{Error::Code::NO_TRACK, "Could not restore the selected video track"};
            }
        }
        avcodec_flush_buffers(decoder_.get());
        av_frame_unref(current_.get());
        av_frame_unref(next_.get());
        av_packet_unref(packet_.get());
        image_.reset();
        has_current_ = has_next_ = draining_ = eof_ = false;
        next_time_                                  = input_.Start(*stream_);
        next_duration_                              = {};
        rewind_needed_                              = false;
    }

    /**
     * @brief Decode one future picture from the stream.
     * @return True when a future picture is available.
     */
    bool LoadNext() {
        if (has_next_ || eof_) {
            return has_next_;
        }
        for (;;) {
            const auto received = avcodec_receive_frame(decoder_.get(), next_.get());
            if (received == AVERROR_EOF) {
                eof_ = true;
                return false;
            }
            if (received != AVERROR(EAGAIN)) {
                CheckDecode(received, "Decode video frame");
                const auto pts    = next_->best_effort_timestamp;
                const auto length = next_->duration;
                next_time_ =
                    pts == AV_NOPTS_VALUE
                        ? MediaTime(av_sat_add64(next_time_.count(), next_duration_.count()))
                        : input_.ToTime(*stream_, pts);
                next_duration_ = length > 0
                                     ? MediaTime(av_rescale_q(
                                           length, stream_->time_base, Detail::kMediaTimeBase))
                                     : nominal_;
                has_next_      = true;
                return true;
            }
            if (draining_) {
                throw Error{Error::Code::DECODE, "Video decoder did not finish draining"};
            }
            // Skip audio, subtitles and other tracks. Submit null exactly once at demux EOF.
            bool available = false;
            while ((available = input_.Read(packet_.get())) &&
                   packet_->stream_index != stream_->index) {
                av_packet_unref(packet_.get());
            }
            const auto sent =
                avcodec_send_packet(decoder_.get(), available ? packet_.get() : nullptr);
            av_packet_unref(packet_.get());
            CheckDecode(sent, "Submit encoded video");
            draining_ = !available;
        }
    }

    /**
     * @brief Promote the lookahead without copying its image planes.
     */
    void Advance() {
        current_.swap(next_);
        av_frame_unref(next_.get());
        current_time_     = next_time_;
        current_duration_ = next_duration_;
        has_current_      = true;
        has_next_         = false;
        image_.reset();
    }

    /**
     * @brief Convert the selected frame on demand and reuse it until the cursor advances.
     * @return Shared packed image independent of the decoder.
     */
    VideoFramePtr Image() {
        if (image_) {
            return image_;
        }
        XFrame      downloaded;  // Software copy only when the decoder produced a hardware surface.
        const auto* picture = current_.get();
        if (current_->hw_frames_ctx) {
            downloaded.reset(av_frame_alloc());
            if (!downloaded) {
                throw std::bad_alloc();
            }
            Detail::Check(
                av_hwframe_transfer_data(downloaded.get(), current_.get(), 0),
                Error::Code::DECODE,
                "Download hardware video frame");
            Detail::Check(
                av_frame_copy_props(downloaded.get(), current_.get()),
                Error::Code::DECODE,
                "Copy hardware video frame metadata");
            picture = downloaded.get();
        }
        info_.hardware_device_ = current_->hw_frames_ctx ? hw_device_ : "";
        const auto width       = picture->width;
        const auto height      = picture->height;
        const auto bytes       = av_image_get_buffer_size(AV_PIX_FMT_RGBA, width, height, 1);
        Detail::Check(bytes, Error::Code::DECODE, "Check decoded image dimensions");
        auto image              = std::make_shared<VideoFrame>();
        image->width_           = width;
        image->height_          = height;
        image->stride_          = width * 4;
        image->timestamp_       = current_time_;
        image->duration_        = current_duration_;
        const auto  format      = static_cast<AVPixelFormat>(picture->format);
        const auto* pixelFormat = av_pix_fmt_desc_get(format);
        image->opaque_          = pixelFormat && (pixelFormat->flags & AV_PIX_FMT_FLAG_ALPHA) == 0;
        image->pixels_.resize(static_cast<std::size_t>(bytes) + AV_INPUT_BUFFER_PADDING_SIZE);

        scaler_.reset(sws_getCachedContext(
            scaler_.release(),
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
        if (!scaler_) {
            throw Error{Error::Code::UNSUPPORTED, "Cannot convert decoded video to RGBA"};
        }
        const auto* matrix = sws_getCoefficients(ColorMatrix(picture->colorspace));
        Detail::Check(
            sws_setColorspaceDetails(
                scaler_.get(),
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
        Detail::Check(
            sws_scale(scaler_.get(), picture->data, picture->linesize, 0, height, rows, strides),
            Error::Code::DECODE,
            "Convert decoded video");
        Orient(*image, info_.rotation_);
        image_ = std::move(image);
        return image_;
    }

    using XFrame =
        XOS::Detail::FfmpegPtr<AVFrame, av_frame_free>;  ///< Owned reference to a decoded frame.
    Detail::MediaInput input_;                           ///< Demuxer owning the selected stream.
    AVStream*          stream_;                          ///< Selected stream borrowed from input_.
    VideoInfo          info_;                            ///< Source metadata.
    XOS::Detail::FfmpegPtr<AVCodecContext, avcodec_free_context> decoder_;  ///< Video decoder.
    XOS::Detail::FfmpegPtr<AVPacket, av_packet_free> packet_{av_packet_alloc()};  ///< Demux buffer.
    XFrame current_{av_frame_alloc()};  ///< Selected decoded picture.
    XFrame next_{av_frame_alloc()};     ///< Lookahead in presentation order.
    std::unique_ptr<SwsContext, decltype(&sws_freeContext)> scaler_{nullptr, sws_freeContext};
    VideoFramePtr                                           image_;  ///< Last converted image.
    MediaTime     nominal_{};                                        ///< Fallback frame interval.
    MediaTime     current_time_{};                                   ///< Current presentation time.
    MediaTime     current_duration_{};          ///< Duration of the selected picture.
    MediaTime     next_time_{};                 ///< Lookahead or last decoded presentation time.
    MediaTime     next_duration_{};             ///< Duration of the lookahead.
    bool          has_current_{};               ///< Whether current_ contains a decoded picture.
    bool          has_next_{};                  ///< Whether next_ contains a future picture.
    bool          draining_{};                  ///< Whether demux EOF was sent to the decoder.
    Acceleration  acceleration_;                ///< Startup hardware selection policy.
    AVPixelFormat hw_format_{AV_PIX_FMT_NONE};  ///< Pixel format of the negotiated hardware device.
    const char*   hw_device_{""};               ///< Name of the selected device, owned by FFmpeg.
    std::atomic<bool>
         hardware_rejected_{};  ///< Set by FFmpeg's format callback on required failure.
    bool eof_{};                ///< Whether the decoder has no remaining output.
    bool indexed_seek_{true};   ///< Use timestamp seeking until this demuxer rejects it.
    bool rewind_needed_{};      ///< Cursor is untrusted until the next successful reset.
};

/**
 * @brief Probe container metadata without opening the selected video decoder.
 * @param path Local file.
 * @param options Optional stream index and input cancellation.
 * @return Metadata or a typed probing error.
 */
Result<VideoInfo> VideoReader::Probe(
    const std::filesystem::path& path,
    const VideoDecodeOptions&    options) {
    return Detail::Run(Error::Code::INPUT, [&] {
        Detail::MediaInput input(path, options.stop_);
        auto*              video = input.Find(AVMEDIA_TYPE_VIDEO, options.track_);
        if (!video) {
            throw Error{Error::Code::NO_TRACK, "The source has no video track"};
        }
        return ReadVideoInfo(input, *video);
    });
}

/**
 * @brief Open a local video inside the typed error boundary.
 * @param path Local file.
 * @param options Track, hardware policy and cancellation.
 * @return Initialized decoder.
 */
Result<std::unique_ptr<VideoReader>> VideoReader::Open(
    const std::filesystem::path& path,
    const VideoDecodeOptions&    options) {
    return OpenWithCancellation(path, options, {});
}

/**
 * @brief Open a reader allowing a preview request to also cancel initial probing.
 * @param path Local input path.
 * @param options Decoder and lifetime cancellation settings.
 * @param operation Optional per-request cancellation.
 * @return Owned reader or a typed input error.
 */
Result<std::unique_ptr<VideoReader>> VideoReader::OpenWithCancellation(
    const std::filesystem::path& path,
    const VideoDecodeOptions&    options,
    Common::StopToken            operation) {
    return Detail::Run(Error::Code::INPUT, [&] {
        return std::unique_ptr<VideoReader>(
            new VideoReader(std::make_unique<Impl>(MediaSource::File(path), options, operation)));
    });
}

/**
 * @brief Open an owned source inside the typed error boundary.
 * @param source File, memory buffer or HTTP(S) URL.
 * @param options Track selection, acceleration and cancellation.
 * @return Owned reader.
 */
Result<std::unique_ptr<VideoReader>> VideoReader::OpenSource(
    const MediaSource&        source,
    const VideoDecodeOptions& options) {
    return Detail::Run(Error::Code::INPUT, [&] {
        return std::unique_ptr<VideoReader>(
            new VideoReader(std::make_unique<Impl>(source, options, Common::StopToken{})));
    });
}

/**
 * @brief Open the reader on a bounded background queue.
 * @param path Owned source path.
 * @param options Owned decoder options.
 * @return Future with the same result as Open().
 */
std::future<Result<std::unique_ptr<VideoReader>>> VideoReader::OpenAsync(
    std::filesystem::path path,
    VideoDecodeOptions    options) {
    return Detail::RunAsync(
        [path = std::move(path), options = std::move(options)] { return Open(path, options); });
}

/**
 * @brief Check the actual hardware decode path by decoding one frame.
 * @param path Local video file to test.
 * @param options Track, backend preference and cancellation.
 * @return Device name when hardware decodes a frame, or an empty value when unavailable.
 */
Result<std::optional<std::string>> VideoReader::ProbeHardware(
    const std::filesystem::path& path,
    const VideoDecodeOptions&    options) {
    return Detail::Run(Error::Code::DECODE, [&]() -> std::optional<std::string> {
        auto settings          = options;
        settings.acceleration_ = Acceleration::REQUIRED;
        auto opened            = Open(path, settings);
        if (!opened) {
            if (opened.GetError().code_ == Error::Code::UNSUPPORTED) {
                return std::nullopt;
            }
            throw std::move(opened).GetError();
        }
        auto& reader = *opened.GetValue();
        auto  frame  = reader.Read();
        if (!frame) {
            if (frame.GetError().code_ == Error::Code::UNSUPPORTED) {
                return std::nullopt;
            }
            throw std::move(frame).GetError();
        }
        if (!frame.GetValue()) {
            throw Error{Error::Code::DECODE, "The video contains no decodable frames"};
        }
        return reader.Info().hardware_device_.empty()
                   ? std::nullopt
                   : std::optional<std::string>(reader.Info().hardware_device_);
    });
}

/**
 * @brief Own a fully opened decoder.
 * @param impl Reader implementation.
 */
VideoReader::VideoReader(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {
}

/**
 * @brief Release owned decoding resources.
 */
VideoReader::~VideoReader() = default;

/**
 * @brief Inspect the source.
 * @return Metadata valid for this reader's lifetime.
 */
const VideoInfo& VideoReader::Info() const noexcept {
    return impl_->Info();
}

/**
 * @brief Decode the next image in presentation order.
 * @return Shared image, a successful null at EOF, or an error.
 */
Result<VideoFramePtr> VideoReader::Read() {
    return Detail::Run(Error::Code::DECODE, [&] { return impl_->Read(); });
}

/**
 * @brief Fetch a frame by presentation time.
 * @param time Container-relative position.
 * @return Shared image or an error.
 */
Result<VideoFramePtr> VideoReader::FrameAt(MediaTime time) {
    return FrameAtWithCancellation(time, {});
}

/** @brief Seek individual drag positions accurately and reuse the decoder when possible. */
Result<VideoFramePtr> VideoReader::ScrubFrameAt(MediaTime time, Common::StopToken stop) {
    auto result =
        Detail::Run(Error::Code::DECODE, [&] { return impl_->FrameAt(time, stop, true); });
    if (!result && result.GetError().code_ == Error::Code::CANCELLED) {
        impl_->RecoverAfterInterruptedRead();
    }
    return result;
}

/**
 * @brief Fetch a frame with cancellation for the current preview request.
 * @param time Container-relative position.
 * @param operation Token scoped to the current request.
 * @return Shared image or a typed error.
 */
Result<VideoFramePtr> VideoReader::FrameAtWithCancellation(
    MediaTime         time,
    Common::StopToken operation) {
    return Detail::Run(Error::Code::DECODE, [&] { return impl_->FrameAt(time, operation); });
}

/**
 * @brief Inspect the decoder's drained status.
 * @return True when no future frame remains.
 */
bool VideoReader::AtEnd() const noexcept {
    return impl_->AtEnd();
}

}  // namespace XOS::AV
