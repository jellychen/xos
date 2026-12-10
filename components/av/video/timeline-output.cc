/**
 * @file timeline-output.cc
 * @brief Encodes fitted video frames and mixed stereo PCM to a staged MP4.
 */

#include "timeline-output.h"
#include "export-control.h"
#include "frame-storage.h"
#include "operation.h"
#include "video-encoder.h"
#include "../audio/audio-format.h"

#include <algorithm>
#include <array>
#include <cmath>

extern "C" {
#include <libavutil/imgutils.h>
#include <libavutil/hwcontext.h>
}

namespace XOS::AV::Detail {

/**
 * @brief Start an MP4 with the selected output dimensions and optional AAC.
 * @param path Final output path.
 * @param width Output pixel width.
 * @param height Output pixel height.
 * @param hasAudio Whether to add the audio stream.
 * @param settings Encoder settings.
 */
TimelineOutput::TimelineOutput(
    const std::filesystem::path& path,
    int                          width,
    int                          height,
    bool                         hasAudio,
    const CompositionSettings&   settings)
    : muxer_(path, "mp4") {
    if (!picture_ || !sound_ || !packet_) {
        throw std::bad_alloc();
    }
    OpenVideo(width, height, settings);
    if (hasAudio) {
        OpenAudio();
    }
    muxer_.WriteHeader();
}

/**
 * @brief Open the video encoder and allocate a reusable YUV frame.
 * @param width Output pixel width.
 * @param height Output pixel height.
 * @param settings Frame rate, target bitrate, and optional encoder.
 */
void TimelineOutput::OpenVideo(int width, int height, const CompositionSettings& settings) {
    video_       = OpenVideoEncoder(*muxer_.Format()->oformat, width, height, settings);
    video_track_ = AddStream(*video_);
    video_track_->avg_frame_rate = video_->framerate;
    picture_->format             = UploadFormat(*video_);
    picture_->width              = width;
    picture_->height             = height;
    picture_->colorspace         = video_->colorspace;
    picture_->color_range        = video_->color_range;
    Check(av_frame_get_buffer(picture_.get(), 32), Error::Code::ENCODE, "Allocate output picture");
}

/**
 * @brief Open an AAC encoder for the shared 48 kHz stereo mix.
 */
void TimelineOutput::OpenAudio() {
    const auto* codec = avcodec_find_encoder(AV_CODEC_ID_AAC);
    if (!codec) {
        throw Error{Error::Code::UNSUPPORTED, "MP4 export requires an AAC encoder"};
    }
    audio_.reset(avcodec_alloc_context3(codec));
    if (!audio_) {
        throw std::bad_alloc();
    }
    audio_->sample_rate = kAudioSampleRate;
    audio_->time_base   = {1, kAudioSampleRate};
    audio_->sample_fmt  = AV_SAMPLE_FMT_FLTP;
    audio_->bit_rate    = 192000;
    audio_->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    av_channel_layout_default(&audio_->ch_layout, kAudioChannelCount);
    Check(avcodec_open2(audio_.get(), codec, nullptr), Error::Code::ENCODE, "Open AAC encoder");
    if (audio_->frame_size <= 0) {
        throw Error{Error::Code::UNSUPPORTED, "AAC encoder has no fixed sample block size"};
    }
    audio_track_        = AddStream(*audio_);
    sound_->format      = audio_->sample_fmt;
    sound_->sample_rate = audio_->sample_rate;
    sound_->nb_samples  = audio_->frame_size;
    Check(
        av_channel_layout_copy(&sound_->ch_layout, &audio_->ch_layout),
        Error::Code::ENCODE,
        "Configure output stereo layout");
    Check(av_frame_get_buffer(sound_.get(), 0), Error::Code::ENCODE, "Allocate output audio block");
}

/**
 * @brief Add a container stream carrying the encoder's format.
 * @param encoder Open encoder.
 * @return Configured stream owned by the muxer.
 */
AVStream* TimelineOutput::AddStream(const AVCodecContext& encoder) {
    auto* stream = avformat_new_stream(muxer_.Format(), nullptr);
    if (!stream) {
        throw std::bad_alloc();
    }
    stream->time_base = encoder.time_base;
    Check(
        avcodec_parameters_from_context(stream->codecpar, &encoder),
        Error::Code::ENCODE,
        "Configure output track");
    return stream;
}

/**
 * @brief Fit a picture into the output bounds with black letterboxing or pillarboxing.
 * @param image Packed display-oriented image, or null for a black frame.
 * @param index Output frame number.
 */
void TimelineOutput::WriteVideo(const VideoFrame* image, std::int64_t index) {
    Check(av_frame_make_writable(picture_.get()), Error::Code::ENCODE, "Prepare output picture");
    const auto                    width  = picture_->width;
    const auto                    height = picture_->height;
    const auto                    format = static_cast<AVPixelFormat>(picture_->format);
    std::array<std::ptrdiff_t, 4> blackStrides{
        picture_->linesize[0], picture_->linesize[1], picture_->linesize[2], picture_->linesize[3]};
    Check(
        av_image_fill_black(
            picture_->data, blackStrides.data(), format, AVCOL_RANGE_MPEG, width, height),
        Error::Code::ENCODE,
        "Clear output picture");
    if (image) {
        std::vector<std::uint8_t> padded;  // Normally empty because timeline pictures are padded.
        const auto*               data  = PaddedRgba(*image, padded);
        const auto                scale = std::min(
            static_cast<double>(width) / image->width_,
            static_cast<double>(height) / image->height_);
        const auto fitWidth =
            std::clamp(static_cast<int>(std::lround(image->width_ * scale)) & ~1, 2, width);
        const auto fitHeight =
            std::clamp(static_cast<int>(std::lround(image->height_ * scale)) & ~1, 2, height);
        const auto x       = ((width - fitWidth) / 2) & ~1;  // Match 4:2:0 chroma alignment.
        const auto y       = ((height - fitHeight) / 2) & ~1;
        const auto chromaX = format == AV_PIX_FMT_NV12 ? x : x / 2;
        scaler_.reset(sws_getCachedContext(
            scaler_.release(),
            image->width_,
            image->height_,
            AV_PIX_FMT_RGBA,
            fitWidth,
            fitHeight,
            format,
            SWS_BILINEAR,
            nullptr,
            nullptr,
            nullptr));
        if (!scaler_) {
            throw Error{Error::Code::UNSUPPORTED, "Cannot scale the source image for MP4 export"};
        }
        const auto* matrix = sws_getCoefficients(SWS_CS_ITU709);
        Check(
            sws_setColorspaceDetails(scaler_.get(), matrix, 1, matrix, 0, 0, 1 << 16, 1 << 16),
            Error::Code::ENCODE,
            "Configure MP4 output color");
        const std::uint8_t* source[4]       = {data};
        const int           sourceStride[4] = {image->stride_};
        std::uint8_t*       destination[4]  = {
            picture_->data[0] + static_cast<std::ptrdiff_t>(y) * picture_->linesize[0] + x,
            picture_->data[1] + static_cast<std::ptrdiff_t>(y / 2) * picture_->linesize[1] +
                chromaX,
            picture_->data[2]
                       ? picture_->data[2] + static_cast<std::ptrdiff_t>(y / 2) * picture_->linesize[2] +
                      x / 2
                       : nullptr};
        Check(
            sws_scale(
                scaler_.get(),
                source,
                sourceStride,
                0,
                image->height_,
                destination,
                picture_->linesize),
            Error::Code::ENCODE,
            "Fit video frame");
    }
    picture_->pts      = index;
    picture_->duration = 1;
    if (video_->hw_frames_ctx) {
        Frame surface(av_frame_alloc());
        if (!surface) {
            throw std::bad_alloc();
        }
        Check(
            av_hwframe_get_buffer(video_->hw_frames_ctx, surface.get(), 0),
            Error::Code::ENCODE,
            "Allocate hardware encoding surface");
        Check(
            av_hwframe_transfer_data(surface.get(), picture_.get(), 0),
            Error::Code::ENCODE,
            "Upload picture to hardware encoder");
        Check(
            av_frame_copy_props(surface.get(), picture_.get()),
            Error::Code::ENCODE,
            "Copy output picture metadata");
        Write(*video_, *video_track_, surface.get());
    } else {
        Write(*video_, *video_track_, picture_.get());
    }
}

/**
 * @brief Convert interleaved mixer samples to clipped planar stereo expected by AAC.
 * @param samples Interleaved stereo PCM.
 * @param first Presentation timestamp in sample frames.
 */
void TimelineOutput::WriteAudio(std::span<const float> samples, std::int64_t first) {
    sound_->nb_samples = audio_->frame_size;
    Check(av_frame_make_writable(sound_.get()), Error::Code::ENCODE, "Prepare AAC input");
    sound_->nb_samples = static_cast<int>(samples.size() / kAudioChannelCount);
    sound_->pts        = first;
    for (std::size_t channel = 0; channel < kAudioChannelCount; ++channel) {
        auto* plane = reinterpret_cast<float*>(sound_->extended_data[channel]);
        for (int frame = 0; frame < sound_->nb_samples; ++frame) {
            const auto sample =
                samples[static_cast<std::size_t>(frame) * kAudioChannelCount + channel];
            plane[frame] = std::isnan(sample) ? 0.0f : std::clamp(sample, -1.0f, 1.0f);
        }
    }
    Write(*audio_, *audio_track_, sound_.get());
}

/**
 * @brief Provide the output audio block size.
 * @return AAC block size in sample frames, or zero without audio.
 */
int TimelineOutput::AudioBlock() const noexcept {
    return audio_ ? audio_->frame_size : 0;
}

/**
 * @brief Submit a frame and write every packet immediately available from the encoder.
 * @param encoder Live codec context.
 * @param stream Stream used to scale packet timestamps.
 * @param frame Picture, PCM block, or null to start draining.
 */
void TimelineOutput::Write(AVCodecContext& encoder, AVStream& stream, AVFrame* frame) {
    Check(avcodec_send_frame(&encoder, frame), Error::Code::ENCODE, "Submit output frame");
    for (;;) {
        const auto received = avcodec_receive_packet(&encoder, packet_.get());
        if (received == AVERROR(EAGAIN) || received == AVERROR_EOF) {
            return;
        }
        Check(received, Error::Code::ENCODE, "Encode output packet");
        av_packet_rescale_ts(packet_.get(), encoder.time_base, stream.time_base);
        packet_->stream_index = stream.index;
        muxer_.WritePacket(packet_.get());
    }
}

/**
 * @brief Write delayed packets before finalizing the container.
 * @param control Output progress and cancellation settings.
 */
void TimelineOutput::Finish(const ExportControl& control) {
    CheckStop(control.stop_);
    Write(*video_, *video_track_, nullptr);
    if (audio_) {
        Write(*audio_, *audio_track_, nullptr);
    }
    Publish(muxer_, control);
}

}  // namespace XOS::AV::Detail
